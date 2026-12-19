// Copyright (c) 2026 Nelaric Contributors
// Resolve declarations before activation. The registry never owns a program, receiver or World.
#include "ModServiceDirectory.h"

#include "ModExtensionWorld.h"
#include "ModGameInstanceSession.h"
#include "ModServiceContract.h"
#include "ModSdkBindings.h"

namespace Mod::Extension
{
namespace
{
bool Granted(const FModExtensionSession& Session, const FString& ModId, FName Permission)
{
	const auto* Grants = Session.GrantRestrictions.Find(ModId);
	return Grants && (Permission.IsNone() || !Grants->IsSet() || Grants->GetValue().Contains(Permission));
}

template <typename T>
bool ResolveInterface(const T& Entry, const API::FRegistry& Registry, Env::FServiceDesc& Out, FString& Error)
{
	const auto* Game = Registry.FindServiceType(Entry.TypeId, *Entry.Signature);
	if (!Entry.Interface)
	{
		if (!Game)
		{
			Error = TEXT("Missing game service type: ") + Entry.TypeId.ToString();
		}
		return Game != nullptr;
	}

	Out.Name = Entry.Id.ToString();
	Out.TypeId = Entry.TypeId.ToString();
	Out.Signature = Entry.Signature;
	Out.bGameInstance = Entry.bGameInstance;
	if (!Env::Contract::Read(*Entry.Interface, Out, &Loader::HashPackagePlan, Error))
	{
		return false;
	}
	if (!Out.bGameInterface)
	{
		return true;
	}
	const auto* Catalog = Env::GetGameCatalog();
	if (!Game || !Catalog || !Env::Contract::MatchesGame(*Catalog, Out) || Out.Methods.Num() != Game->APIs.Num())
	{
		Error = TEXT("Invalid published game service interface: ") + Out.Name;
		return false;
	}
	TSet<FString> Seen;
	for (const auto& Method : Out.Methods)
	{
		if (Seen.Contains(Method.Id) || !Game->APIs.ContainsByPredicate(
		                                    [&](const auto& Export)
		                                    {
			                                    return Method.Id.Equals(Export.ExportId, ESearchCase::CaseSensitive) &&
			                                           Method.Signature.Equals(Export.Signature,
			                                                                   ESearchCase::CaseSensitive);
		                                    }))
		{
			Error = TEXT("Undeclared game service method: ") + Method.Id;
			return false;
		}
		Seen.Add(Method.Id);
	}
	return true;
}
} // namespace

bool ReadServiceContracts(const Loader::FMountedPackage& Package, const API::FRegistry& Registry,
                          TArrayView<Env::FClassDesc> Classes, FString& Error)
{
	for (const auto& Offer : Package.Extensions.Provides)
	{
		auto Interface = MakeShared<Env::FServiceDesc>();
		if (!ResolveInterface(Offer, Registry, *Interface, Error))
		{
			return false;
		}
		if (Offer.ClassId.IsEmpty())
		{
			continue;
		}
		const auto* Implementation = Package.Implementations.FindByPredicate(
		    [&](const auto& Class) { return Class.ClassId.Equals(Offer.ClassId, ESearchCase::CaseSensitive); });
		if (!Implementation || (Implementation->Scope == TEXT("GameInstance")) != Offer.bGameInstance)
		{
			Error = TEXT("Missing service class or mismatched scope: ") + Offer.ClassId;
			return false;
		}
		if (!Classes.IsEmpty())
		{
			auto* Owner = Classes.FindByPredicate(
			    [&](const auto& Class) { return Class.ClassId.Equals(Offer.ClassId, ESearchCase::CaseSensitive); });
			if (!Owner)
			{
				Error = TEXT("No admitted implementation for ") + Offer.ClassId;
				return false;
			}
			Owner->Services.Add(Interface);
		}
	}
	for (const auto& Need : Package.Extensions.Services)
	{
		auto Interface = MakeShared<Env::FServiceDesc>();
		if (!ResolveInterface(Need, Registry, *Interface, Error))
		{
			return false;
		}
		if (Need.Interface)
		{
			for (auto& Class : Classes)
			{
				Class.Imports.Add(Interface);
			}
		}
	}
	return true;
}

Env::FServiceHandle FServiceDirectory::NewHandle()
{
	check(IsInGameThread());
	// A retained handle cannot accidentally identify a replacement in a later session or World.
	static uint64 NextRegistration = 1;
	return {NextRegistration ? NextRegistration++ : 0};
}

bool FServiceDirectory::Register(const Loader::FMountedPackage& Package, const TSharedPtr<FModProgram>& Program,
                                 TConstArrayView<FModReceiver> Receivers, uint64 WorldId, FString& Error)
{
	const auto Pinned = Session.Pin();
	if (!Pinned)
	{
		Error = TEXT("Expired service session.");
		return false;
	}
	for (const auto& Offer : Package.Extensions.Provides)
	{
		if (!Offer.Interface || Offer.bGameInstance != (WorldId == 0))
		{
			continue;
		}
		const auto* Receiver = Receivers.FindByPredicate(
		    [&](const FModReceiver& Candidate)
		    { return Candidate.Info.Class.ClassId.Equals(Offer.ClassId, ESearchCase::CaseSensitive); });
		const FKey Key(WorldId, Offer.Id);
		if (!Receiver || !IsValid(Receiver->Owner.Get()) || Providers.Contains(Key) ||
		    !Granted(*Pinned, Package.ModId, Offer.Permission))
		{
			Error = Package.ModId + TEXT(": invalid, ungranted or duplicate service ") + Offer.Id.ToString();
			return false;
		}
		const auto* Interface = Receiver->Info.Class.Services.FindByPredicate(
		    [&](const auto& Item) { return Item && Item->Name == Offer.Id.ToString(); });
		if (!Interface)
		{
			Error = Package.ModId + TEXT(": missing service implementation for ") + Offer.Id.ToString();
			return false;
		}
		const auto Handle = NewHandle();
		if (!Handle.Value)
		{
			Error = TEXT("Service registration ID space exhausted.");
			return false;
		}
		Providers.Add(Key, FEndpoint{Package.ModId, Program, Receiver->Owner.Get(), Receiver->Info.InstanceId,
		                             *Interface, Offer.Permission, Offer.Version, Handle});
	}
	return true;
}

bool FServiceDirectory::Start(FModExtensionSession& Owner, FString& Error)
{
	Session = Owner.AsShared();
	for (int32 Index = 0; Index < Owner.Mods.Num(); ++Index)
	{
		auto& Program = Owner.Mods[Index];
		if (!Register(*Owner.Packages[Index], Program, Program->Persistent, 0, Error))
		{
			return false;
		}
	}
	for (const auto& Package : Owner.Packages)
	{
		for (const auto& Need : Package->Extensions.Services)
		{
			if (Need.bGameInstance && Need.bRequired && !Available(Need, Package->ModId, 0))
			{
				Error = Package->ModId + TEXT(": missing session service ") + Need.Id.ToString();
				return false;
			}
		}
	}
	// One tick per GameInstance, even when multiple Worlds overlap during travel.
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
	    [Weak = Session](float)
	    {
		    const auto Pinned = Weak.Pin();
		    const auto Directory = Pinned ? Pinned->Services : nullptr;
		    if (!Directory)
		    {
			    return false;
		    }
		    if (Pinned->bReady)
		    {
			    Directory->Tick();
		    }
		    return true;
	    }));
	return true;
}

FServiceDirectory::~FServiceDirectory()
{
	FTSTicker::RemoveTicker(Ticker);
}

bool FServiceDirectory::RegisterWorld(FModExtensionWorld& World, FString& Error)
{
	for (const auto& Mod : World.Mods)
	{
		if (!Register(*Mod.Package, Mod.Program, Mod.Receivers, World.WorldId, Error))
		{
			return false;
		}
	}
	return true;
}

void FServiceDirectory::CloseWorld(uint64 WorldId)
{
	check(WorldId);
	for (auto It = Providers.CreateIterator(); It; ++It)
	{
		if (It.Key().Key == WorldId)
		{
			It.RemoveCurrent();
		}
	}
	Retire(WorldId, nullptr);
}

bool FServiceDirectory::Available(const Loader::FServiceDependency& Need, const FString& Consumer, uint64 WorldId) const
{
	const auto Pinned = Session.Pin();
	const auto* Endpoint = Providers.Find(FKey(Need.bGameInstance ? 0 : WorldId, Need.Id));
	return Pinned && Endpoint && Endpoint->ModId == Need.Provider && Endpoint->Program.IsValid() &&
	       Endpoint->Owner.IsValid() && Endpoint->Interface->TypeId == Need.TypeId.ToString() &&
	       Endpoint->Interface->Signature == Need.Signature && Need.Versions.Contains(Endpoint->Version) &&
	       Granted(*Pinned, Consumer, Endpoint->Permission) && Granted(*Pinned, Endpoint->ModId, Endpoint->Permission);
}

const FModReceiver* FServiceDirectory::Resolve(const FEndpoint& Endpoint, FModExtensionWorld* World)
{
	const auto Program = Endpoint.Program.Pin();
	const auto* Owner = Endpoint.Owner.Get();
	if (!Program || !Owner)
	{
		return nullptr;
	}
	const auto* Receiver = World ? World->FindReceiver(*Owner)
	                             : Program->Persistent.FindByPredicate([Owner](const FModReceiver& Entry)
	                                                                   { return Entry.Owner.Get() == Owner; });
	return Receiver && Receiver->Info.InstanceId == Endpoint.Instance ? Receiver : nullptr;
}
} // namespace Mod::Extension
