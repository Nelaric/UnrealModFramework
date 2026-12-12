// Copyright (c) 2026 Nelaric Contributors
#include "UnitTests.modextensionsabi.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>

namespace
{
struct FWorldEvents
{
	uint64_t Session;
	uint64_t Count = 0;
	UMF_Ext_event_ue_common_modtestactor_value_changed_Value LastValue = 0;

	bool Record(const char* Operation) const
	{
		const char* Path = std::getenv("UMF_TEST_EVENT_TRACE");
		if (!Path)
		{
			return true;
		}
		std::ofstream Trace(Path, std::ios::app);
		Trace << Operation << ' ' << Session << ' ' << Count << ' ' << LastValue << '\n';
		Trace.close();
		return !Trace.fail();
	}
};

uint32_t UMF_EXTENSION_CALL Observe(uint64_t User, const UMF_ExtensionCallV0* Call, UMF_ExtensionReplyV0* Reply)
{
	auto* State = reinterpret_cast<FWorldEvents*>(static_cast<uintptr_t>(User));
	if (!State || !Call || !Reply || Call->StructSize != sizeof(*Call) || Reply->StructSize != sizeof(*Reply) ||
	    !Call->Value || Call->ValueSize != sizeof(State->LastValue))
	{
		return UMF_ExtensionInvalid;
	}
	++State->Count;
	std::memcpy(&State->LastValue, Call->Value, sizeof(State->LastValue));
	Reply->Action = UMF_ExtensionContinue;
	return State->Record("event") ? UMF_ExtensionOk : UMF_ExtensionCallbackFailed;
}

void UMF_EXTENSION_CALL Close(uint64_t User)
{
	auto* State = reinterpret_cast<FWorldEvents*>(static_cast<uintptr_t>(User));
	State->Record("close");
	delete State;
}

uint32_t UMF_EXTENSION_CALL OpenWorld(uint64_t, const UMF_ExtensionHostV0* Host, uint64_t Session,
                                      UMF_ExtensionSessionV0* Out)
{
	if (!Host || !Out || Host->StructSize != sizeof(*Host) || Host->Version != UMF_NATIVE_SDK_ABI_VERSION ||
	    !Host->Register)
	{
		return UMF_ExtensionSignature;
	}
	auto* State = new (std::nothrow) FWorldEvents{Session};
	if (!State)
	{
		return UMF_ExtensionUnavailable;
	}
	const uint64_t User = reinterpret_cast<uintptr_t>(State);
	const UMF_ExtensionRegistrationV0 Registration{sizeof(UMF_ExtensionRegistrationV0),
	                                               UMF_ExtensionEvent,
	                                               UMF_ExtensionObserve,
	                                               0,
	                                               UMF_Ext_event_ue_common_modtestactor_value_changed_ID,
	                                               UMF_Ext_event_ue_common_modtestactor_value_changed_SIGNATURE,
	                                               "mod-b-observe",
	                                               User,
	                                               &Observe};
	uint64_t Token = 0;
	const uint32_t Result = Host->Register(Session, &Registration, &Token);
	if (Result != UMF_ExtensionOk)
	{
		Close(User);
		return Result;
	}
	*Out = {sizeof(*Out), UMF_NATIVE_SDK_ABI_VERSION, User, &Close};
	if (!State->Record("open"))
	{
		return UMF_ExtensionCallbackFailed;
	}
	return UMF_ExtensionOk;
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
