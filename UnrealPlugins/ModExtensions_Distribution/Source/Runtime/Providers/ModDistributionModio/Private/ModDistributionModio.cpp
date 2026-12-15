// Copyright (c) 2026 Nelaric Contributors
// Registers the mod.io provider while this optional runtime module is loaded.
#include "ModioRequest.h"

#include "Modules/ModuleManager.h"

namespace Mod::Distribution::Modio
{
/** @brief Stateless adapter. Each operation owns its own user, configuration
 * and transfers.
 */
class FProvider final : public IProvider
{
public:
	virtual bool Supports(EModProviderOperation Operation) const override
	{
		switch (Operation)
		{
		case EModProviderOperation::Search:
		case EModProviderOperation::Details:
		case EModProviderOperation::Versions:
		case EModProviderOperation::Download:
		case EModProviderOperation::Subscribe:
		case EModProviderOperation::Unsubscribe:
		case EModProviderOperation::Subscriptions:
		case EModProviderOperation::Publish:
		case EModProviderOperation::Statistics:
		case EModProviderOperation::CheckConnection:
			return true;
		default:
			return false;
		}
	}

	virtual TFunction<void()> Execute(const FProviderContext& Context, const FModProviderRequest& Request,
	                                  FProgress Progress, FComplete Complete) override
	{
		const TSharedRef<FOperation> Operation =
		    MakeShared<FOperation>(Request, MoveTemp(Progress), MoveTemp(Complete));
		Operation->Start(Context);
		return [Weak = TWeakPtr<FOperation>(Operation)]()
		{
			if (const TSharedPtr<FOperation> Pending = Weak.Pin())
			{
				Pending->Cancel();
			}
		};
	}
};

/** @brief Unregister only a factory owned by this module. The dispatcher
 * cancels outstanding operations.
 */
class FProviderModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		bRegistered = RegisterProviderFactory(TEXT("Modio"), [](FName) { return MakeShared<FProvider>(); });
	}

	virtual void ShutdownModule() override
	{
		if (bRegistered)
		{
			UnregisterProviderFactory(TEXT("Modio"));
			bRegistered = false;
		}
	}

private:
	bool bRegistered = false;
};
} // namespace Mod::Distribution::Modio

IMPLEMENT_MODULE(Mod::Distribution::Modio::FProviderModule, ModDistributionModio)
