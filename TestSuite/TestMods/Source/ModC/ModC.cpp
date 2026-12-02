// Copyright (c) 2026 Nelaric Contributors
#include "UnitTests.modextensionsabi.h"

#include <cstdlib>
#include <fstream>

namespace
{
uint32_t UMF_EXTENSION_CALL RejectPost(uint64_t, const UMF_ExtensionCallV1*, UMF_ExtensionReplyV1*)
{
	return UMF_ExtensionCallbackFailed;
}
} // namespace

extern "C" UMF_EXTENSION_EXPORT uint32_t UMF_EXTENSION_CALL UMF_RegisterExtensionsV1(const UMF_ExtensionHostV1* Host,
                                                                                     uint64_t Session,
                                                                                     UMF_ExtensionSessionV1* Out)
{
	if (!Host || !Out || Host->StructSize != sizeof(*Host) || Host->Version != UMF_EXTENSION_ABI_VERSION ||
	    !Host->Register)
	{
		return UMF_ExtensionSignature;
	}
	*Out = {sizeof(*Out), 0, 0, nullptr};
	const UMF_ExtensionRegistrationV1 Registration{sizeof(UMF_ExtensionRegistrationV1),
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
