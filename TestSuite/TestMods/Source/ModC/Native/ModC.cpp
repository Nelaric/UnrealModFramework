// Copyright (c) 2026 Nelaric Contributors
#include "UnitTests.modextensionsabi.h"

#include <cstdlib>
#include <fstream>

namespace
{
uint32_t UMF_EXTENSION_CALL RejectPost(uint64_t, const UMF_ExtensionCallV0*, UMF_ExtensionReplyV0*)
{
	return UMF_ExtensionCallbackFailed;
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
	                                               UMF_ExtensionPost,
	                                               UMF_ExtensionObserve,
	                                               0,
	                                               UMF_Ext_hook_ue_common_modtestactor_change_value_ID,
	                                               UMF_Ext_hook_ue_common_modtestactor_change_value_SIGNATURE,
	                                               "mod-c-reject-post",
	                                               0,
	                                               &RejectPost};
	uint64_t Token = 0;
	const uint32_t Result = Host->Register(Session, &Registration, &Token);
	if (const char* Path = std::getenv("UMF_TEST_REGISTRATION_TRACE"))
	{
		std::ofstream Trace(Path, std::ios::app);
		Trace << (Result == UMF_ExtensionDenied ? "denied"
		          : Result == UMF_ExtensionOk   ? "accepted"
		                                        : "unexpected")
		      << '\n';
		Trace.close();
		if (Trace.fail())
		{
			return UMF_ExtensionCallbackFailed;
		}
	}
	return Result;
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
