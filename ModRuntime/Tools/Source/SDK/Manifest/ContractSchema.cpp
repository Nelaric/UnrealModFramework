// Copyright (c) 2026 Nelaric Contributors
#include "ContractSchema.h"

#include "Contracts/ArtifactProtocol.h"
#include "SDK/Manifest/JsonDocument.h"

#include <nlohmann/json.hpp>
#include <string_view>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

void ContractSchema::RequireClientABIFormat(const Json& Document)
{
	JsonDocument::RequireFormat(Document, Tools::ArtifactProtocol::ClientABI.Name,
	                            {Tools::ArtifactProtocol::ClientABI.Version});
}

const char* ContractSchema::ContractIdentityKey(const Json& Document, const char* Key)
{
	if (std::string_view(Key) == "nativeABIHash")
	{
		const int FirstVersion = Document.at("format") == Tools::ArtifactProtocol::GeneratedArtifacts.Name ? 3 : 2;
		if (Document.at("schemaVersion") < FirstVersion)
		{
			return "nativeA"
			       "biHash";
		}
	}
	return Key;
}
} // namespace Mod::SDKTool
