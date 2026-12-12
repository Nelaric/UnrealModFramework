// Copyright (c) 2026 Nelaric Contributors
#include "UnitTests.modextensionsabi.h"

#include <cstring>
#include <limits>

namespace
{
using FValue = UMF_Ext_hook_ue_common_modtestactor_change_value_Value;

uint32_t UMF_EXTENSION_CALL ModifyInput(uint64_t, const UMF_ExtensionCallV0* Call, UMF_ExtensionReplyV0* Reply)
{
	if (!Call || !Reply || Call->StructSize != sizeof(*Call) || Reply->StructSize != sizeof(*Reply) || !Call->Value ||
	    !Reply->Value || Call->ValueSize != sizeof(FValue) || Reply->ValueSize != sizeof(FValue))
	{
		return UMF_ExtensionInvalid;
	}
	FValue Value;
	std::memcpy(&Value, Call->Value, sizeof(Value));
	if (Value > std::numeric_limits<FValue>::max() - 10)
	{
		return UMF_ExtensionInvalid;
	}
	Value += 10;
	std::memcpy(Reply->Value, &Value, sizeof(Value));
	Reply->Action = UMF_ExtensionWrite;
	return UMF_ExtensionOk;
}

uint32_t UMF_EXTENSION_CALL OpenWorld(uint64_t, const UMF_ExtensionHostV0* Host, uint64_t Session,
                                      UMF_ExtensionSessionV0* Out)
{
	if (!Host || !Out || Host->StructSize != sizeof(*Host) || Host->Version != UMF_NATIVE_SDK_ABI_VERSION ||
	    !Host->Register)
	{
		return UMF_ExtensionSignature;
	}
	*Out = {sizeof(*Out), UMF_NATIVE_SDK_ABI_VERSION, 0, nullptr};
	const UMF_ExtensionRegistrationV0 Registration{sizeof(UMF_ExtensionRegistrationV0),
	                                               UMF_ExtensionPre,
	                                               UMF_ExtensionModifyInput,
	                                               0,
	                                               UMF_Ext_hook_ue_common_modtestactor_change_value_ID,
	                                               UMF_Ext_hook_ue_common_modtestactor_change_value_SIGNATURE,
	                                               "mod-a-modify-input",
	                                               0,
	                                               &ModifyInput};
	uint64_t Token = 0;
	return Host->Register(Session, &Registration, &Token);
}
} // namespace

extern "C" UMF_EXTENSION_EXPORT uint32_t UMF_EXTENSION_CALL UMF_OpenGameInstanceV0(const UMF_GameInstanceHostV0* Host,
                                                                                   uint64_t,
                                                                                   UMF_GameInstanceSessionV0* Out)
{
	if (!Host || !Out || Host->StructSize != sizeof(*Host) || Host->Version != UMF_GAME_INSTANCE_ABI_VERSION)
	{
		return UMF_ExtensionSignature;
	}
	*Out = {sizeof(*Out), UMF_GAME_INSTANCE_ABI_VERSION, 0, &OpenWorld, [](uint64_t) {}};
	return UMF_ExtensionOk;
}
