// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionNexus.cpp
 * @brief Registers Nexus sessions and drains all asynchronous work before
 * module shutdown.
 */
#include "ModProvider.h"

#include "Modules/ModuleManager.h"
#include "NexusOperation.h"

namespace Mod::Distribution::Nexus
{
/** @brief Registry adapter. Credentials come from each execution context,
 * including after logout.
 */
class FProvider final : public IProvider
{
public:
	explicit FProvider(TSharedRef<FRuntime> InRuntime) : Runtime(MoveTemp(InRuntime))
	{
	}

	bool Supports(EModProviderOperation Operation) const override
	{
		switch (Operation)
		{
		case EModProviderOperation::Search:
		case EModProviderOperation::Details:
		case EModProviderOperation::Versions:
		case EModProviderOperation::Download:
		case EModProviderOperation::Publish:
		case EModProviderOperation::Statistics:
		case EModProviderOperation::CheckConnection:
			return true;
		default:
			// Nexus tracking is a notification preference. It does not subscribe to package installation.
			return false;
		}
	}

	TFunction<void()> Execute(const FProviderContext& Context, const FModProviderRequest& Request, FProgress Progress,
	                          FComplete Complete) override
	{
		if (Runtime->bClosing || !Supports(Request.Operation))
		{
			FModProviderResult Result{};
			Result.ErrorCode = Runtime->bClosing ? TEXT("Cancelled") : TEXT("Unsupported");
			Result.Error = Runtime->bClosing ? TEXT("Nexus is shutting down.") : TEXT("Unsupported Nexus operation.");
			Complete(MoveTemp(Result));
			return {};
		}

		const TSharedRef<FOperation> Op =
		    MakeShared<FOperation>(*Runtime, Context, Request, MoveTemp(Progress), MoveTemp(Complete));
		Runtime->Active.Add(Op);
		Op->Start();
		return [Weak = TWeakPtr<FOperation>(Op)]()
		{
			if (const TSharedPtr<FOperation> Running = Weak.Pin())
			{
				Running->Cancel();
			}
		};
	}

private:
	TSharedRef<FRuntime> Runtime;
};

/** @brief A single registry entry creates independent adapters with shared
 * API backoff and domain resolution.
 */
class FModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		Runtime = MakeShared<FRuntime>();
		bRegistered =
		    RegisterProviderFactory(TEXT("Nexus"), [State = Runtime.ToSharedRef()](FName) -> TSharedPtr<IProvider>
		                            { return MakeShared<FProvider>(State); });
	}

	void ShutdownModule() override
	{
		Runtime->bClosing = true;
		if (bRegistered)
		{
			UnregisterProviderFactory(TEXT("Nexus"));
		}
		while (!Runtime->Active.IsEmpty())
		{
			const TSharedRef<FOperation> Op = Runtime->Active.Last();
			Op->Cancel();
		}
		Runtime.Reset();
	}

private:
	TSharedPtr<FRuntime> Runtime;
	bool bRegistered = false;
};
} // namespace Mod::Distribution::Nexus

IMPLEMENT_MODULE(Mod::Distribution::Nexus::FModule, ModDistributionNexus)
