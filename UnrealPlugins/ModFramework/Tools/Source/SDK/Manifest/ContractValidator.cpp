// Copyright (c) 2026 Nelaric Contributors
#include "ContractValidator.h"

#include "Contracts/ArtifactProtocol.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "Common/NativeHookLayout.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
// The producer owns the wire names and version. Check the shape used by the
// compiler here, then compare it with the host descriptor in ReadTargets.
void ValidateWasmContract(const Json& Wasm)
{
	if (!Wasm.is_object() || Wasm.value("target", "") != "wasm32" || !Wasm.at("version").is_number_unsigned() ||
	    !Wasm.at("imports").is_array() || !Wasm.at("exports").is_array() || Wasm.at("exports").empty() ||
	    Wasm.at("version") != 1 || Wasm.value("module", "") != "umf.v1")
	{
		throw std::runtime_error("Incomplete wasm32 authoring contract. Regenerate the SDK producer targets.");
	}
	JsonDocument::Text(Wasm, "module");
	JsonDocument::Text(Wasm, "factoryPrefix");
	std::set<std::string> Imports, Exports;
	for (const auto& Import : Wasm.at("imports"))
	{
		if (!Import.is_string() || Import.get_ref<const std::string&>().empty() ||
		    !Imports.insert(Import.get<std::string>()).second)
		{
			throw std::runtime_error("Invalid or duplicate WASM import in SDK contract.");
		}
	}
	for (const auto& Export : Wasm.at("exports"))
	{
		const auto Name = JsonDocument::Text(Export, "name");
		if (!Exports.insert(Name).second || !Export.at("parameters").is_string() || !Export.at("result").is_string())
		{
			throw std::runtime_error("Invalid or duplicate WASM export: " + Name);
		}
	}
}
} // namespace

void ContractValidator::ValidateContract(SDKRequest& Request)
{
	const Json& Contract = Request.Contract;
	JsonDocument::RequireFormat(Contract, Tools::ArtifactProtocol::SDKContract.Name,
	                            Tools::ArtifactProtocol::SDKContract.Version);
	if (Contract.value("status", "") != "Complete" || Contract.value("unresolvedTypeCount", -1) != 0 ||
	    Contract.value("adapterABI", "") != "ContextHandlesV0")
	{
		std::string Error = "SDK requires a complete ContextHandlesV0 contract.";
		if (const auto APIs = Contract.find("unsupportedAPIs"); APIs != Contract.end() && !APIs->empty())
		{
			Error += " These APIs have no compatible SDK projection: " + APIs->dump();
		}
		else if (Contract.contains("apis") && Contract.at("apis").empty() && !Contract.contains("extensions"))
		{
			Error += " Export a host content contract or declare a supported API, Hook or Event.";
		}
		throw std::runtime_error(Error);
	}
	for (const char* Key : {"contractHash", "projectionHash", "nativeABIHash"})
	{
		Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(Contract, Key), Key);
	}
	if (Contract.contains("connectionDescriptor"))
	{
		const auto Descriptor = JsonDocument::Text(Contract, "connectionDescriptor");
		PortableNames::PortablePath(Descriptor);
		if (PortableNames::Fold(Descriptor) == "contract/sdkcontract.json")
		{
			throw std::runtime_error("Connection descriptor conflicts with the published SDK contract path.");
		}
	}
	if (Contract.contains("wasm"))
	{
		ValidateWasmContract(Contract.at("wasm"));
	}
	if (Contract.value("sdkCallVersion", 0) != 1 ||
	    (Contract.contains("nativeAuthoringVersion") &&
	     (!Contract.contains("wasm") || Contract.value("nativeAuthoringVersion", 0) != 1)))
	{
		throw std::runtime_error("This C++ authoring projection has no supported WASM interface. "
		                         "Regenerate the game and Editor contracts together.");
	}
	const bool bHasLifecycle = Contract.contains("modLifecycle");
	if (bHasLifecycle)
	{
		const Json& Lifecycle = Contract.at("modLifecycle");
		if (!Lifecycle.is_object() || !Lifecycle.contains("schemaVersion") ||
		    !Lifecycle.at("schemaVersion").is_number_integer() || Lifecycle.at("schemaVersion") != 0 ||
		    JsonDocument::Text(Lifecycle, "module") != "ModEnv" ||
		    JsonDocument::Text(Lifecycle, "resource") != "Contract/ModLifecycle.json")
		{
			throw std::runtime_error("Unsupported global Mod lifecycle projection.");
		}
		Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(Lifecycle, "resourceHash"), "modLifecycle.resourceHash");
	}
	if (bHasLifecycle &&
	    (!Contract.contains("blueprintBehaviorVersion") ||
	     !Contract.at("blueprintBehaviorVersion").is_number_integer() || Contract.at("blueprintBehaviorVersion") != 0))
	{
		throw std::runtime_error("Unsupported Blueprint behavior projection.");
	}
	if (Contract.contains("extensions"))
	{
		const auto& Extensions = Contract.at("extensions");
		if (!Extensions.is_array() || Extensions.size() > 1024 || !bHasLifecycle)
		{
			throw std::runtime_error("SDK extension declarations require the lifecycle projection.");
		}
		const std::set<std::string> Scalars{"float", "double", "int32", "int64", "bool", "uint8"};
		std::set<std::string> Ids;
		for (const auto& Entry : Extensions)
		{
			const auto Id = JsonDocument::Text(Entry, "id");
			const auto Kind = JsonDocument::Text(Entry, "kind");
			const bool bHook = Kind == "Hook";
			const auto Scalar = Entry.value("inputType", "");
			const bool bProjected = Scalar == "Struct" || Scalar == "Object";
			const bool bNativeCall = Scalar == "NativeCall";
			if (bNativeCall)
			{
				const auto& Payload = Entry.at("payload");
				const auto& Arguments = Payload.at("arguments");
				const auto Result = JsonDocument::Text(Payload, "result");
				const auto* ResultType = Mod::Tools::FindNativeHookScalar(Result);
				if (!bHook || Payload.value("kind", "") != "NativeCall" || !Arguments.is_array() ||
				    (Result != "void" && !ResultType))
				{
					throw std::runtime_error("Invalid SDK native Hook signature: " + Id);
				}
				std::size_t Size = ResultType ? ResultType->Size : 1;
				for (const auto& Argument : Arguments)
				{
					const auto* Type = Argument.is_string()
					                       ? Mod::Tools::FindNativeHookScalar(Argument.get_ref<const std::string&>())
					                       : nullptr;
					if (!Type || Size > std::numeric_limits<std::int32_t>::max() - Type->Size)
					{
						throw std::runtime_error("Invalid SDK native Hook argument layout: " + Id);
					}
					Size += Type->Size;
				}
			}
			if (bProjected)
			{
				const auto& Payload = Entry.at("payload");
				if (!Payload.is_object() || Payload.value("kind", "") != Scalar ||
				    JsonDocument::Text(Payload, "type").empty() ||
				    (Scalar == "Struct" ? JsonDocument::Text(Payload, "layout").empty()
				                        : JsonDocument::Text(Payload, "viewId").empty()))
				{
					throw std::runtime_error("Invalid SDK payload projection: " + Id);
				}
				if (Scalar == "Struct")
				{
					const auto Type = JsonDocument::Text(Payload, "blueprintType");
					PortableNames::Identifier(Type);
					const auto Expected = "ModExtensionPayload_" + Mod::BuildTool::Hash::HashBytes(Id).substr(0, 16);
					if (Type != Expected)
					{
						throw std::runtime_error("Invalid SDK Blueprint payload type: " + Id);
					}
				}
				if (Scalar == "Object")
				{
					Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(Payload, "viewSignature"),
					                                    "payload view signature");
				}
			}
			if ((Kind != "Event" && !bHook) || !Id.starts_with(bHook ? "hook/" : "event/") || !Ids.insert(Id).second ||
			    Entry.value("scope", "") != "World" || Entry.value("thread", "") != "GameThread" ||
			    (!bProjected && !bNativeCall && !Scalars.contains(Scalar)) ||
			    Entry.value("resultType", "") != (bHook ? Scalar : "void") ||
			    (Entry.contains("immediateUnsubscribe") && (bHook || !Entry.at("immediateUnsubscribe").is_boolean())))
			{
				throw std::runtime_error("Unsupported SDK extension: " + Id);
			}
			Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(Entry, "signatureHash"), "extension signature");
		}
	}
	const Json& Types = Contract.at("types");
	const Json& APIs = Contract.at("apis");
	const bool bHasContent = Contract.contains("hostContentDigest");
	if (bHasContent)
	{
		Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(Contract, "hostContentDigest"), "hostContentDigest");
	}
	const bool bSupported = !Contract.contains("unsupportedAPIs") ||
	                        (Contract.at("unsupportedAPIs").is_array() && Contract.at("unsupportedAPIs").empty());
	const bool bWithoutCalls = APIs.is_array() && APIs.empty() && bHasLifecycle && bSupported &&
	                           ((Contract.contains("extensions") && !Contract.at("extensions").empty()) || bHasContent);
	if (!Types.is_array() || Types.size() > 128 || !APIs.is_array() || APIs.size() > 1024 ||
	    (!bWithoutCalls && APIs.empty()))
	{
		throw std::runtime_error(
		    "SDK requires bounded type and API arrays with a gameplay or portable content contract.");
	}
	std::set<std::string> TypeIds;
	std::set<std::string> Names, ServiceFunctions;
	std::map<std::string, std::string> WorldProviders;
	const std::string Plugin = JsonDocument::Text(Request.Document, "pluginName");
	for (const std::string& Name :
	     {"F" + Plugin + "PlayerContext", "E" + Plugin + "CallOutcome", "U" + Plugin + "Library"})
	{
		Names.insert(PortableNames::Fold(Name));
	}
	for (const Json& Type : Types)
	{
		const std::string Name = JsonDocument::Text(Type, "cppName");
		if (Type.contains("worldSubsystemSignature"))
		{
			if (!Contract.contains("modLifecycle") || !Contract.contains("connectionDescriptor"))
			{
				throw std::runtime_error("A World subsystem view requires lifecycle and native connection artifacts.");
			}
			const auto Signature = JsonDocument::Text(Type, "worldSubsystemSignature");
			Mod::BuildTool::Hash::RequireDigest(Signature, "World subsystem signature");
			WorldProviders.emplace(JsonDocument::Text(Type, "id"), Signature);
		}
		if (Type.contains("serviceSignature"))
		{
			if (!bHasLifecycle)
			{
				throw std::runtime_error("A World service view requires the lifecycle projection.");
			}
			Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(Type, "serviceSignature"), "service signature");
			if (!ServiceFunctions.insert(PortableNames::Fold("AcquireService_" + Name)).second)
			{
				throw std::runtime_error("Duplicate generated service binding name.");
			}
		}
		PortableNames::Identifier(Name);
		if (Type.value("kind", "") != "ObjectReference" || Name.front() != 'F' ||
		    !TypeIds.insert(JsonDocument::Text(Type, "id")).second || !Names.insert(PortableNames::Fold(Name)).second)
		{
			throw std::runtime_error("SDK types must be unique public ObjectReference structures.");
		}
	}
	for (const auto& Entry : Contract.value("extensions", Json::array()))
	{
		if (Entry.value("inputType", "") == "Object")
		{
			const auto& Payload = Entry.at("payload");
			const auto Id = JsonDocument::Text(Payload, "viewId");
			if (!std::any_of(Types.begin(), Types.end(),
			                 [&](const auto& Type)
			                 {
				                 return JsonDocument::Text(Type, "id") == Id &&
				                        Type.value("serviceSignature", "") ==
				                            JsonDocument::Text(Payload, "viewSignature");
			                 }))
			{
				throw std::runtime_error("SDK has no matching World payload view: " + Id);
			}
		}
	}
	std::set<std::string> APIIds;
	std::set<std::string> Functions;
	bool bHasGetter = false;
	bool bHasMethod = false;
	bool bHasTypedMethod = false;
	for (const Json& API : APIs)
	{
		const std::string Id = JsonDocument::Text(API, "id");
		const std::string Name = JsonDocument::Text(API, "name");
		{
			const auto& Binding = API.at("operation");
			const auto SignatureId = JsonDocument::Text(Binding, "signatureId");
			if (JsonDocument::Text(Binding, "operationId") != Id || Binding.at("scope") != API.at("scope") ||
			    Binding.value("stage", "") != "API" || !Binding.at("signature").is_object() ||
			    Mod::BuildTool::Hash::HashBytes(Binding.at("signature").dump()) != SignatureId)
			{
				throw std::runtime_error("Mismatched SDK operation for " + Id);
			}
			Mod::BuildTool::Hash::RequireDigest(SignatureId, "SDK signatureId");
		}
		PortableNames::Identifier(Name);
		if (!APIIds.insert(Id).second || !Functions.insert(PortableNames::Fold(Name)).second ||
		    (API.value("scope", "") != "Player" && API.value("scope", "") != "World") ||
		    API.value("thread", "") != "GameThread")
		{
			throw std::runtime_error("Unsupported or duplicate SDK API: " + Id);
		}
		JsonDocument::Text(API, "displayName");
		Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(API, "signatureHash"), "API signatureHash");
		Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(API, "projectionHash"), "API projectionHash");
		const Json& Permissions = API.at("permissions");
		if (!Permissions.is_array() || Permissions.size() > 128)
		{
			throw std::runtime_error("API permissions must be a bounded array: " + Id);
		}
		std::set<std::string> SeenPermissions;
		for (const Json& Permission : Permissions)
		{
			if (!Permission.is_string() || Permission.get<std::string>().empty() ||
			    !SeenPermissions.insert(Permission.get<std::string>()).second)
			{
				throw std::runtime_error("Empty or duplicate permission: " + Id);
			}
		}
		const Json& Native = API.at("native");
		PortableNames::Identifier(JsonDocument::Text(Native, "symbol"));
		PortableNames::PortablePath(JsonDocument::Text(Native, "header"));
		const std::string Shape = JsonDocument::Text(API, "shape");
		if (bHasLifecycle && API.contains("provider"))
		{
			PortableNames::Identifier(JsonDocument::Text(API, "blueprintProviderClass"));
			JsonDocument::Text(API, "nativeProviderTypeId");
		}
		if (API.contains("hostBlueprint"))
		{
			if (Shape != "TypedMethod" || API.at("scope") != "World" || API.contains("provider") ||
			    !API.contains("targetTypeId") || !Contract.contains("connectionDescriptor"))
			{
				throw std::runtime_error("A Blueprint API needs a world object target and native connection: " + Id);
			}
			const auto TypeId = JsonDocument::Text(API, "targetTypeId");
			const auto Signature = JsonDocument::Text(API.at("hostBlueprint"), "callingTableHash");
			Mod::BuildTool::Hash::RequireDigest(Signature, "hostBlueprint.callingTableHash");
			if (const auto [It, Added] = WorldProviders.emplace(TypeId, Signature); !Added && It->second != Signature)
			{
				throw std::runtime_error("Conflicting calling table signatures for Blueprint provider " + TypeId);
			}
		}
		if (Shape == "ObjectGetter")
		{
			if (!TypeIds.contains(JsonDocument::Text(API, "resultTypeId")) ||
			    API.value("provider", "") != "LocalPlayerSubsystem" || API.value("scope", "") != "Player" ||
			    API.value("nullResult", "") != "Error")
			{
				throw std::runtime_error("ObjectGetter needs a resolved player provider, type, and null policy.");
			}
			bHasGetter = true;
		}
		else if (Shape == "FloatMethod")
		{
			if (!TypeIds.contains(JsonDocument::Text(API, "targetTypeId")))
			{
				throw std::runtime_error("FloatMethod target is not a public object reference.");
			}
			const std::string Parameter = JsonDocument::Text(API, "parameterName");
			PortableNames::Identifier(Parameter);
			if (Parameter == "Target" || Parameter == "Outcome" || Parameter == "Value" || Parameter == "NativeValue" ||
			    Parameter == "Status")
			{
				throw std::runtime_error("Float parameter collides with an SDK adapter parameter.");
			}
			JsonDocument::Text(API, "parameterId");
			bHasMethod = true;
		}
		else if (Shape == "TypedMethod")
		{
			const bool bProvider = API.contains("provider");
			if (bProvider ? (API.value("provider", "") != "LocalPlayerSubsystem" ||
			                 API.value("scope", "") != "Player" || API.contains("targetTypeId"))
			              : !TypeIds.contains(JsonDocument::Text(API, "targetTypeId")))
			{
				throw std::runtime_error("TypedMethod requires a public target or player provider: " + Id);
			}
			static const std::set<std::string_view> Scalars = {"bool",  "float", "double", "int8",   "int16", "int32",
			                                                   "int64", "uint8", "uint16", "uint32", "uint64"};
			const Json& Parameters = API.at("parameters");
			if (!Parameters.is_array() || Parameters.size() > 64 || !API.at("blueprint").is_boolean())
			{
				throw std::runtime_error("Invalid TypedMethod parameters: " + Id);
			}
			for (const Json& Parameter : Parameters)
			{
				const std::string Kind = JsonDocument::Text(Parameter, "kind");
				if (Kind == "ObjectInput")
				{
					PortableNames::Identifier(JsonDocument::Text(Parameter, "class"));
					PortableNames::Identifier(JsonDocument::Text(Parameter, "module"));
					PortableNames::PortablePath(JsonDocument::Text(Parameter, "include"));
					if (!Parameter.at("const").is_boolean())
					{
						throw std::runtime_error("Invalid object parameter qualification: " + Id);
					}
				}
				else if (Kind == "ObjectReference")
				{
					if (!TypeIds.contains(JsonDocument::Text(Parameter, "typeId")) ||
					    !Parameter.at("const").is_boolean() || !Contract.contains("connectionDescriptor") ||
					    !bHasLifecycle)
					{
						throw std::runtime_error("Object reference parameters require a public view and lifecycle: " +
						                         Id);
					}
				}
				else if (Kind != "StringInput" &&
				         (Kind != "Scalar" || !Scalars.contains(JsonDocument::Text(Parameter, "cppType"))))
				{
					throw std::runtime_error("Unsupported TypedMethod parameter: " + Id);
				}
			}
			const Json& Result = API.at("result");
			const std::string Kind = JsonDocument::Text(Result, "kind");
			if (Kind != "Void" && (Kind == "ObjectReference"
			                           ? !TypeIds.contains(JsonDocument::Text(Result, "typeId"))
			                           : Kind != "Scalar" || !Scalars.contains(JsonDocument::Text(Result, "cppType"))))
			{
				throw std::runtime_error("Unsupported TypedMethod result: " + Id);
			}
			bHasTypedMethod = true;
		}
		else
		{
			throw std::runtime_error("Unsupported projected API shape: " + Shape);
		}
	}
	if (!WorldProviders.empty() || !ServiceFunctions.empty())
	{
		bool bReservedName = Functions.contains("connecthost");
		for (const auto& Function : ServiceFunctions)
		{
			bReservedName |= Functions.contains(Function);
		}
		if (Contract.contains("modLifecycle"))
		{
			for (const Json& Type : Types)
			{
				if (WorldProviders.contains(JsonDocument::Text(Type, "id")))
				{
					bReservedName |=
					    Functions.contains("acquire_" + PortableNames::Fold(JsonDocument::Text(Type, "cppName")));
				}
			}
		}
		if (bReservedName)
		{
			throw std::runtime_error("An API name conflicts with a generated SDK binding method.");
		}
	}
	if (!bWithoutCalls && !bHasTypedMethod && (!bHasGetter || !bHasMethod))
	{
		throw std::runtime_error("This SDK adapter requires an object getter and a float instance method.");
	}
	for (const Json& API : APIs)
	{
		if (API.at("shape") == "FloatMethod")
		{
			const bool bReachable = std::any_of(APIs.begin(), APIs.end(),
			                                    [&](const Json& Getter) {
				                                    return Getter.at("shape") == "ObjectGetter" &&
				                                           Getter.at("resultTypeId") == API.at("targetTypeId");
			                                    });
			if (!bReachable)
			{
				throw std::runtime_error("No getter returns the method's public target type: " +
				                         JsonDocument::Text(API, "id"));
			}
		}
	}
}

void ContractValidator::ValidateConnectionDescriptor(const SDKRequest& Request)
{
	if (!Request.Contract.contains("connectionDescriptor"))
	{
		return;
	}
	if (Request.ConnectionArtifact.is_null())
	{
		throw std::runtime_error("Missing declared public native connection descriptor.");
	}
	const fs::path Path =
	    Mod::BuildTool::Path::PathFromUtf8(JsonDocument::Text(Request.ConnectionArtifact, "sourcePath"));
	const Json Connection = JsonDocument::ReadJson(Path);
	JsonDocument::RequireFormat(Connection, Tools::ArtifactProtocol::ClientABI.Name,
	                            Tools::ArtifactProtocol::ClientABI.Version);
	if (Request.Contract.contains("wasm") &&
	    (!Connection.contains("wasm") || Request.Contract.at("wasm") != Connection.at("wasm")))
	{
		throw std::runtime_error("WASM interface differs between the SDK and the host descriptor.");
	}
	if (Connection.value("sdkCallVersion", 0) != 1 || Connection.value("status", "") != "Complete" ||
	    !Connection.contains("abiVersion") || !Connection.at("abiVersion").is_number_integer() ||
	    Connection.at("abiVersion") != 0 || Connection.value("adapterABI", "") != "ContextHandlesV0")
	{
		throw std::runtime_error("Native connection descriptor does not match the SDK contract.");
	}
	for (const char* Key : {"contractHash", "projectionHash", "nativeABIHash"})
	{
		if (Connection.at(Key) != Request.Contract.at(Key))
		{
			throw std::runtime_error(std::string("Native connection descriptor mismatch: ") + Key);
		}
	}
	for (const Json& API : Request.Contract.at("apis"))
	{
		if (!std::any_of(Connection.at("apis").begin(), Connection.at("apis").end(),
		                 [&](const Json& Entry)
		                 {
			                 return Entry.at("id") == API.at("id") && Entry.at("operation") == API.at("operation") &&
			                        Entry.at("symbol") == API.at("native").at("symbol") &&
			                        Entry.at("signatureHash") == API.at("signatureHash") &&
			                        Entry.at("projectionHash") == API.at("projectionHash");
		                 }))
		{
			throw std::runtime_error("Native connection descriptor is missing a matching API: " +
			                         JsonDocument::Text(API, "id"));
		}
	}
}
} // namespace Mod::SDKTool
