// Copyright (c) 2026 Nelaric Contributors
#include "NativeSDKWriter.h"

#include "Execution/WorkflowPlan.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Editor/DevelopmentEditorResources.h"
#include "SDK/Generation/BehaviorStages.h"
#include "SDK/Generation/CppLiteral.h"
#include "SDK/Generation/GeneratedFile.h"
#include "SDK/Generation/TypedMethodWriter.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"

#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace
{
constexpr auto License = "// Copyright (c) 2026 Nelaric Contributors\n";
constexpr std::string_view ResourcePrefix = "NativeSDK/";

struct FBehavior
{
	std::string TypeId;
	std::string Base = "UObject";
	std::string Header;
	std::vector<const Json*> APIs;
	std::vector<const Json*> Channels;
};

std::string ExtensionIdentifier(const std::string& Id)
{
	std::string Result = "UMF_Ext_";
	for (const unsigned char C : Id)
	{
		Result += std::isalnum(C) ? static_cast<char>(C) : '_';
	}
	return Result;
}

void WriteChannel(std::ostream& Out, const std::string& Owner, const Json& Channel)
{
	const auto Symbol = ExtensionIdentifier(JsonDocument::Text(Channel, "id"));
	Out << "\tstruct " << Symbol << "Channel\n\t{\n"
	    << "\t\tstatic constexpr const char* Id = " << Symbol << "_ID;\n"
	    << "\t\tstatic constexpr const char* Signature = " << Symbol << "_SIGNATURE;\n"
	    << "\t\tusing FValue = " << Symbol << "_Value;\n\n"
	    << "\t\ttemplate <class T, uint32 Stage> static consteval FExtensionOptions Options()\n\t\t{\n"
	    << "\t\t\tif constexpr (requires { { T::ConfigureExtension(Id, Stage) } -> "
	       "std::same_as<FExtensionOptions>; })\n\t\t\t{\n"
	    << "\t\t\t\treturn T::ConfigureExtension(Id, Stage);\n\t\t\t}\n"
	    << "\t\t\treturn {Stage == UMF_ExtensionOn ? UMF_ExtensionWrap : UMF_ExtensionObserve, 0, {}, {}};\n\t\t}\n";
	for (const auto& [Method, Stage] : BehaviorStages(Channel))
	{
		Out << "\n\t\ttemplate <class C> static auto Owner_" << Method << "(void (C::*)())\n"
		    << "\t\t    -> std::bool_constant<!std::is_same_v<C, " << Owner << ">>;\n"
		    << "\t\ttemplate <class T> static consteval bool Overrides_" << Method << "()\n\t\t{\n"
		    << "\t\t\tif constexpr (requires { Owner_" << Method << "(&T::" << Method << "); })\n"
		    << "\t\t\t{\n\t\t\t\treturn decltype(Owner_" << Method << "(&T::" << Method << "))::value;\n\t\t\t}\n"
		    << "\t\t\telse if constexpr (requires { typename T::UMFSuper; } && !std::is_same_v<T, " << Owner
		    << ">)\n\t\t\t{\n\t\t\t\treturn Overrides_" << Method << "<typename T::UMFSuper>();\n\t\t\t}\n"
		    << "\t\t\treturn false;\n\t\t}\n";
	}
	Out << "\n\t\ttemplate <class T> static void Register(FWorld& World, const T& Object)\n\t\t{\n";
	for (const auto& [Method, Stage] : BehaviorStages(Channel))
	{
		Out << "\t\t\tif constexpr (Overrides_" << Method << "<T>())\n\t\t\t{\n"
		    << "\t\t\t\tRegisterOverride<T, " << Owner << ", &" << Owner << "::" << Method << ", " << Symbol
		    << "Channel, UMF_Extension" << Stage << ">(World, Object);\n\t\t\t}\n";
	}
	Out << "\t\t}\n\t};\n\n";
}

void WriteMethod(std::ostream& Class, std::ostream& Bodies, const std::string& Owner, const Json& API,
                 const std::map<std::string, std::string>& Classes)
{
	const auto Name = JsonDocument::Text(API, "name");
	const auto Symbol = JsonDocument::Text(API.at("native"), "symbol");
	const auto Shape = JsonDocument::Text(API, "shape");
	std::string Parameters;
	std::string Arguments = "Target.Context, Target.Object";
	std::string Prepare;
	std::string ResultType = "void";
	std::string NativeType;
	bool bObject = false;
	if (Shape == "ObjectGetter")
	{
		ResultType = "Mod::Native::TGameObject<" + Classes.at(JsonDocument::Text(API, "resultTypeId")) + ">";
		NativeType = "uint64";
		bObject = true;
	}
	else if (Shape == "FloatMethod")
	{
		Parameters = "float Value";
		Arguments += ", Value";
		ResultType = "float";
		NativeType = "float";
	}
	else
	{
		size_t Index = 0;
		for (const auto& Param : API.at("parameters"))
		{
			const auto Kind = JsonDocument::Text(Param, "kind");
			const auto Arg = "Arg" + std::to_string(Index++);
			Parameters += Parameters.empty() ? "" : ", ";
			if (Kind == "StringInput" || Kind == "ObjectInput")
			{
				Parameters += "FStringView " + Arg;
				Prepare += "\tconst auto " + Arg + "Bytes = Mod::Native::Text(" + Arg + ");\n";
				Arguments += ", " + Arg + "Bytes." +
				             (Kind == "ObjectInput" ? "Size ? " + Arg + "Bytes.Data : nullptr" : "Data") + ", " + Arg +
				             "Bytes.Size";
			}
			else if (Kind == "ObjectReference")
			{
				Parameters +=
				    "const Mod::Native::TGameObject<" + Classes.at(JsonDocument::Text(Param, "typeId")) + ">& " + Arg;
				Prepare += "\tconst auto " + Arg + "Path = Mod::Native::ObjectPath(" + Arg + ".GetHandle(), " +
				           (Param.value("const", false) ? "false" : "true") + ");\n";
				Arguments += ", " + Arg + "Path.empty() ? nullptr : " + Arg + "Path.data(), static_cast<uint32>(" +
				             Arg + "Path.size())";
			}
			else
			{
				const auto Type = JsonDocument::Text(Param, "cppType");
				Parameters += Type + " " + Arg;
				Arguments += ", static_cast<" + TypedMethodWriter::NativeScalar(Type) + ">(" + Arg + ")";
			}
		}
		const auto& Result = API.at("result");
		const auto Kind = JsonDocument::Text(Result, "kind");
		if (Kind == "ObjectReference")
		{
			ResultType = "Mod::Native::TGameObject<" + Classes.at(JsonDocument::Text(Result, "typeId")) + ">";
			NativeType = "uint64";
			bObject = true;
		}
		else if (Kind == "Scalar")
		{
			ResultType = JsonDocument::Text(Result, "cppType");
			NativeType = TypedMethodWriter::NativeScalar(ResultType);
		}
	}
	const auto Qualifier = API.value("nativeConst", false) ? " const" : "";
	Class << "\t/// Calls the explicitly exported game operation.\n"
	      << "\t" << ResultType << " " << Name << "(" << Parameters << ")" << Qualifier << ";\n";
	Bodies << "inline " << ResultType << " " << Owner << "::" << Name << "(" << Parameters << ")" << Qualifier
	       << "\n{\n\tconst auto Target = GetGameTarget("
	       << (API.contains("nativeProviderTypeId")
	               ? CppLiteral::Literal(JsonDocument::Text(API, "nativeProviderTypeId"))
	               : "")
	       << ");\n"
	       << Prepare;
	if (!NativeType.empty())
	{
		Bodies << "\t" << NativeType << " Result{};\n";
		Arguments += ", &Result";
	}
	Bodies << "\tMod::Native::Check(::" << Symbol << "(" << Arguments << "));\n";
	if (bObject)
	{
		Bodies << "\treturn " << ResultType << "({Target.Context, Result});\n";
	}
	else if (!NativeType.empty())
	{
		Bodies << "\treturn static_cast<" << ResultType << ">(Result);\n";
	}
	Bodies << "}\n\n";
}
} // namespace

void WriteNativeSDK(const SDKRequest& Request, const fs::path& Directory)
{
	const Json& Contract = Request.Contract;
	if (Contract.value("nativeAuthoringVersion", 0) != 2)
	{
		return;
	}
	const auto& Channels = Contract.contains("extensions") ? Contract.at("extensions") : Json::array();
	const auto Game = JsonDocument::Text(Request.Document, "nativeNamespace");
	const fs::path Include = Directory / "Include" / "SDK" / "Public";
	std::map<std::string, std::string> Classes;
	std::map<std::string, FBehavior> Behaviors;
	std::set<std::string> Filenames{"uobject.h",    "modinstance.h",  "gamenativesdk.h",  "modreflection.h",
	                                "modarchive.h", "modnativesdk.h", "modextensionabi.h"};
	for (const auto& Type : Contract.at("types"))
	{
		const auto Name = JsonDocument::Text(Type, "nativeClass");
		PortableNames::Identifier(Name);
		const auto Id = JsonDocument::Text(Type, "id");
		const auto Header = BehaviorHeaderName(Name, Type.contains("nativeBaseClass"));
		const auto Folded = PortableNames::Fold(Header);
		if (!Filenames.insert(Folded).second || Behaviors.contains(Name))
		{
			throw std::runtime_error("Colliding Native SDK type or header: " + Name);
		}
		Classes.emplace(Id, Name);
		auto& Behavior = Behaviors[Name];
		Behavior.TypeId = Id;
		Behavior.Base = Type.value("nativeBaseClass", "UObject");
		Behavior.Header = Header;
	}
	for (const auto& Channel : Channels)
	{
		if (Channel.contains("nativeClass"))
		{
			const auto Name = JsonDocument::Text(Channel, "nativeClass");
			PortableNames::Identifier(Name);
			Behaviors[Name].Channels.push_back(&Channel);
		}
	}
	std::vector<const Json*> PlayerProviders;
	for (const auto& API : Contract.at("apis"))
	{
		if (API.contains("targetTypeId"))
		{
			Behaviors.at(Classes.at(JsonDocument::Text(API, "targetTypeId"))).APIs.push_back(&API);
		}
		else if (API.contains("nativeProviderTypeId"))
		{
			PlayerProviders.push_back(&API);
		}
	}

	std::ostringstream Header, Bodies, Adapters;
	Header << License << "#pragma once\n\n#include \"ModNativeSDK.h\"\n#include \"" << Game << ".modabi.h\"\n";
	if (!Channels.empty())
	{
		Header << "#include \"" << Game << ".modextensionsabi.h\"\n";
	}
	Header << "\n";
	for (const auto& [Name, Behavior] : Behaviors)
	{
		Header << "class " << Name << ";\n";
	}
	for (const auto& [Alias, Name] : EditorBehaviorAliases(Contract))
	{
		Header << "using " << Alias << " = " << Name << ";\n";
	}
	Header << "\n";
	if (!PlayerProviders.empty())
	{
		Header << "/// Calls explicit APIs on a game-authorized local-player provider.\n"
		       << "class FGamePlayer\n{\npublic:\n"
		       << "\texplicit FGamePlayer(FString InAlias) : Alias(std::move(InAlias)) {}\n";
		for (const auto* API : PlayerProviders)
		{
			WriteMethod(Header, Bodies, "FGamePlayer", *API, Classes);
		}
		Header << "\nprivate:\n"
		       << "\tMod::Native::FGameHandle GetGameTarget(FStringView Type) const\n\t{\n"
		       << "\t\tconst auto World = Mod::Native::CurrentWorld();\n"
		       << "\t\tUMF_NativeObjectHandle Out{};\n"
		       << "\t\tMod::Native::Check(World.Host->ResolveObject(World.Session, UMF_NativeFindPlayerProvider,\n"
		       << "\t\t                                              Mod::Native::Text(Alias), "
		          "Mod::Native::Text(Type), &Out));\n"
		       << "\t\treturn {Out.Context, Out.Object};\n\t}\n\tFString Alias;\n};\n\n";
	}
	// The author class can grant every channel access with one friend declaration.
	Adapters << "namespace Mod::Native\n{\n"
	         << "/// Owns the generated channel types that inspect behavior overrides.\n"
	         << "struct FExtensionChannels\n{\n";
	std::map<std::string, bool> Visited;
	std::vector<std::string> OrderedBehaviors;
	const auto Visit = [&](const auto& Self, const std::string& Name) -> void
	{
		const auto [It, Added] = Visited.try_emplace(Name, false);
		if (!Added)
		{
			if (!It->second)
			{
				throw std::runtime_error("Cyclic Native SDK inheritance at " + Name);
			}
			return;
		}
		const auto Class = Behaviors.find(Name);
		if (Class == Behaviors.end())
		{
			throw std::runtime_error("Unknown Native SDK base class: " + Name);
		}
		if (Class->second.Base != "UObject")
		{
			Self(Self, Class->second.Base);
		}
		OrderedBehaviors.push_back(Name);
		It->second = true;
	};
	for (const auto& [Name, Behavior] : Behaviors)
	{
		Visit(Visit, Name);
	}
	struct BehaviorCode
	{
		std::string Declaration;
		std::string Definitions;
		std::string Bindings;
		std::set<std::string> Methods;
	};
	Tools::WorkflowPlan Render;
	std::map<std::string, Tools::ArtifactRef<BehaviorCode>> Types;
	for (const auto& Name : OrderedBehaviors)
	{
		const auto& Behavior = Behaviors.at(Name);
		if (Name == "UObject" || Name == "UModInstance")
		{
			throw std::runtime_error("Invalid Native SDK behavior name: " + Name);
		}
		const auto File = Behavior.Header.empty() ? BehaviorHeaderName(Name, false) : Behavior.Header;
		if (Behavior.TypeId.empty() && !Filenames.insert(PortableNames::Fold(File)).second)
		{
			throw std::runtime_error("Colliding Native SDK type or header: " + Name);
		}
		const auto* Base = Behavior.Base == "UObject" ? nullptr : &Types.at(Behavior.Base);
		auto Type = Render.Add(
		    [&, Name, File, Base]
		    {
			    const auto& Behavior = Behaviors.at(Name);
			    std::ostringstream Header, Bodies, Adapters;
			    BehaviorCode Code;
			    Header << "/// Public game behavior from the SDK contract.\nclass " << Name << " : public "
			           << Behavior.Base << "\n{\npublic:\n"
			           << "\tusing UMFInterface = " << Name << ";\n"
			           << "\tusing UMFSuper = " << Behavior.Base << ";\n"
			           << "\tstatic constexpr FStringView GameTypeId = " << CppLiteral::Literal(Behavior.TypeId)
			           << ";\n"
			           << "\tstatic const UClass& StaticClass()\n\t{\n\t\tstatic const UClass Type("
			           << CppLiteral::Literal(Name) << ", &UMFSuper::StaticClass(), true);\n\t\treturn Type;\n\t}\n"
			           << "\tconst UClass& GetClass() const override { return StaticClass(); }\n";
			    for (const auto* API : Behavior.APIs)
			    {
				    WriteMethod(Header, Bodies, Name, *API, Classes);
			    }
			    auto& Methods = Code.Methods;
			    if (Base)
			    {
				    Methods = Base->Get().Methods;
			    }
			    for (const auto* API : Behavior.APIs)
			    {
				    const auto Method = JsonDocument::Text(*API, "name");
				    if (!Methods.insert(Method).second)
				    {
					    throw std::runtime_error("Colliding Native SDK member " + Name + "::" + Method);
				    }
			    }
			    for (const auto* Channel : Behavior.Channels)
			    {
				    const auto Symbol = ExtensionIdentifier(JsonDocument::Text(*Channel, "id"));
				    for (const auto& [Method, Stage] : BehaviorStages(*Channel))
				    {
					    if (!Methods.insert(Method).second)
					    {
						    throw std::runtime_error("Colliding hook or event member " + Name + "::" + Method);
					    }
					    Header << "\tusing F" << Method << "Value = " << Symbol << "_Value;\n"
					           << "\tvirtual void " << Method << "() {}\n";
					    if (Stage == "Event")
					    {
						    Header << "\ttemplate <auto Method, class T> static Mod::Native::FDelegateHandle Bind_"
						           << Method << "(T& Receiver);\n";
						    Bodies
						        << "template <auto Method, class T> Mod::Native::FDelegateHandle " << Name << "::Bind_"
						        << Method << "(T& Receiver)\n{\n"
						        << "\treturn Mod::Native::BindDelegate<T, Method, Mod::Native::FExtensionChannels::"
						        << Symbol << "Channel>(Receiver);\n}\n\n";
					    }
				    }
				    WriteChannel(Adapters, Name, *Channel);
			    }
			    Header << "\npublic:\n\ttemplate <class T> static void UMFRegister(Mod::Native::FWorld& World, const "
			              "T& Object);\n"
			           << "};\n\n";
			    Bodies << "template <class T> void " << Name
			           << "::UMFRegister(Mod::Native::FWorld& World, const T& Object)\n{\n";
			    if (Behavior.Base != "UObject")
			    {
				    Bodies << "\t" << Behavior.Base << "::UMFRegister<T>(World, Object);\n";
			    }
			    else if (Behavior.Channels.empty())
			    {
				    Bodies << "\t(void)World;\n\t(void)Object;\n";
			    }
			    for (const auto* Channel : Behavior.Channels)
			    {
				    const auto Symbol = ExtensionIdentifier(JsonDocument::Text(*Channel, "id"));
				    Bodies << "\tMod::Native::FExtensionChannels::" << Symbol << "Channel::Register(World, Object);\n";
			    }
			    Bodies << "}\n\n";
			    GeneratedFile::WriteSource(Include / File,
			                               std::string(License) + "#pragma once\n#include \"GameNativeSDK.h\"\n");
			    Code.Declaration = std::move(Header).str();
			    Code.Definitions = std::move(Bodies).str();
			    Code.Bindings = std::move(Adapters).str();
			    return Code;
		    },
		    Base ? std::vector<Tools::TaskId>{Base->Producer()} : std::vector<Tools::TaskId>{});
		Types.emplace(Name, std::move(Type));
	}
	Render.Run();
	for (const auto& Name : OrderedBehaviors)
	{
		const auto& Code = Types.at(Name).Get();
		Header << Code.Declaration;
		Bodies << Code.Definitions;
		Adapters << Code.Bindings;
	}
	Adapters << "};\n} // namespace Mod::Native\n\n";
	Header << Adapters.str() << Bodies.str()
	       << "inline uint32 UMF_ConnectGame(Mod::Native::FHostQueryResolver Resolve)\n{\n"
	       << (Contract.at("apis").empty() ? "\t(void)Resolve;\n\treturn 0;\n"
	                                       : "\treturn UMF_" + Game + "_ConnectHost(Resolve);\n")
	       << "}\n";
	GeneratedFile::WriteSource(Include / "GameNativeSDK.h", Header.str());
	for (const auto& Resource : GetDevelopmentEditorResources())
	{
		if (Resource.RelativePath.starts_with(ResourcePrefix))
		{
			Mod::BuildTool::File::WriteFileAtomically(Include / Resource.RelativePath.substr(ResourcePrefix.size()),
			                                          {reinterpret_cast<const char*>(Resource.Bytes), Resource.Size});
		}
	}
	StageFiles::CopyFile(Mod::BuildTool::Path::PathFromUtf8(JsonDocument::Text(Request.ClientSource, "sourcePath")),
	                     Directory / "Source" / "ModClient.cpp");
}
} // namespace Mod::SDKTool
