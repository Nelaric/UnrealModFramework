// Copyright (c) 2026 Nelaric Contributors
#include "ModTestBlueprintBase.h"
#if !MOD_API_BOOTSTRAP && __has_include("UnitTests.modviews.h") && __has_include("ModTestActor.h")
#include "ModAPIHostSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModTestActor.h"
#include "UnitTests.modviews.h"
#endif
int32 AModTestBlueprintBase::Evaluate_Implementation(int32 Input) const
{
	return Input;
}
namespace
{
int32 ReadProvider(const AActor& Self, int32 Input, bool Object)
{
#if !MOD_API_BOOTSTRAP && __has_include("UnitTests.modviews.h") && __has_include("ModTestActor.h")
	auto* Host = Self.GetGameInstance()->GetSubsystem<UModAPIHostSubsystem>();
	if (!Host || !Host->GetRegistry())
		return MIN_int32;
	auto Scope = Host->FindOrOpenWorldScope(Self.GetWorld());
	if (!Scope.IsSuccess())
		return MIN_int32;
	auto C = Host->GetRegistry()->CreateCaller(Scope.GetValue(), {});
	if (!C.IsSuccess())
		return MIN_int32;
	auto V = Mod::API::BindView<AModTestActor>(*Host->GetRegistry(), C.GetValue());
	int32 Value = MIN_int32;
	if (V.IsSuccess())
	{
		if (Object)
		{
			auto P = V.GetValue().GetSelf();
			if (P.IsSuccess())
			{
				auto N = P.GetValue().Compute(Input);
				if (N.IsSuccess())
					Value = N.GetValue();
			}
		}
		else
		{
			auto N = V.GetValue().Compute(Input);
			if (N.IsSuccess())
				Value = N.GetValue();
		}
	}
	Host->RevokeCaller(C.GetValue());
	return Value;
#else
	return MIN_int32;
#endif
}
} // namespace
int32 AModTestBlueprintBase::ReadNative(int32 Input) const
{
	return ReadProvider(*this, Input, false);
}
int32 AModTestBlueprintBase::ReadObjectView(int32 Input) const
{
	return ReadProvider(*this, Input, true);
}
