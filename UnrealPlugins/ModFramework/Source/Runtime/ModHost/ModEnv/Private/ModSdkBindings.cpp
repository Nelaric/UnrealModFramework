// Copyright (c) 2026 Nelaric Contributors
// Generated SDK wrappers borrow the current executor frame. Only approved operations may leave it.
#include "ModSdkBindings.h"

#include "Containers/StringConv.h"
#include "ModBehavior.h"
#include "ModInstance.h"
#include "ModSdkCallFrame.h"
#include "ModServiceContract.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

#include <cstring>

namespace Mod::Env
{
Private::FSdkCallFrame* Private::ActiveSdkCall = nullptr;
const uint64* Private::ActiveObjectContext = nullptr;
using Private::ActiveSdkCall;
using Private::FSdkCallFrame;

namespace
{
// Registration runs at module load. Resolve UClasses lazily, after UE has
// finished native type registration. Never retain reflection data in globals.
FVisitParents VisitParents = nullptr;
FDescribeClass DescribeClass = nullptr;
FReadCatalog CatalogSource = nullptr;
TUniquePtr<FGameCatalog> CompiledGameCatalog;

bool IsPublishedParent(const UClass* Parent, Env::EScope Scope)
{
	if (!IsValid(Parent) || !Parent->HasAnyClassFlags(CLASS_Native) ||
	    Parent->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return false;
	}
	if (Scope == Env::EScope::GameInstance)
	{
		return Parent == UModInstance::StaticClass();
	}
	return Scope == Env::EScope::World && Parent->IsChildOf(UModBehavior::StaticClass()) &&
	       Parent->GetOutermost()->GetFName() == TEXT("/Script/GameExport");
}

bool Request(const UObject* Owner, const FCall& Call, TArray<uint8>& Output)
{
	Output.Reset();
	if (!IsCurrentOwner(Owner))
	{
		return false;
	}
	FReply Result;
	FString Error;
	// Re-entry via another language must not borrow the suspended Blueprint.
	auto& Context = ActiveSdkCall->Context;
	const TGuardValue<FSdkCallFrame*> Suspend(ActiveSdkCall, nullptr);
	if (!Context.Invoke(Call, Result, Error))
	{
		return false;
	}
	Output = MoveTemp(Result.Output);
	return true;
}

} // namespace

const FGameCatalog* GetGameCatalog()
{
	if (!IsInGameThread() || !CatalogSource)
	{
		return nullptr;
	}
	if (!CompiledGameCatalog)
	{
		TSharedPtr<FJsonObject> Document;
		auto Parsed = MakeUnique<FGameCatalog>();
		FString Error;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(CatalogSource()), Document) || !Document ||
		    !Contract::ReadCatalog(*Document, *Parsed, Error))
		{
			UE_LOG(LogTemp, Error, TEXT("Invalid compiled SDK catalog: %s"), *Error);
			return nullptr;
		}
		CompiledGameCatalog = MoveTemp(Parsed);
	}
	return CompiledGameCatalog.Get();
}

FCatalogRegistration::FCatalogRegistration(FReadCatalog Read)
{
	if (!Read || CatalogSource)
	{
		UE_LOG(LogTemp, Fatal, TEXT("ModEnv requires one published game operation catalog."));
	}
	CatalogSource = Read;
}

FCatalogRegistration::~FCatalogRegistration()
{
	CompiledGameCatalog.Reset();
	CatalogSource = nullptr;
}

FSDKRegistration::FSDKRegistration(FVisitParents Visit, FDescribeClass Describe)
{
	if (!Visit || !Describe || VisitParents || DescribeClass)
	{
		UE_LOG(LogTemp, Fatal, TEXT("ModEnv requires exactly one compiled GameExport catalog."));
	}
	VisitParents = Visit;
	DescribeClass = Describe;
}

FSDKRegistration::~FSDKRegistration()
{
	DescribeClass = nullptr;
	VisitParents = nullptr;
}

UClass* FindParent(const FString& ParentTypeId, Env::EScope Scope)
{
	if (!IsInGameThread() || !VisitParents || ParentTypeId.IsEmpty())
	{
		return nullptr;
	}
	UClass* Result = nullptr;
	int32 Count = 0;
	VisitParents(
	    [&](UClass* Class, const TCHAR* Id)
	    {
		    if (ParentTypeId.Equals(Id, ESearchCase::CaseSensitive))
		    {
			    ++Count;
			    Result = Class;
		    }
	    });
	return Count == 1 && IsPublishedParent(Result, Scope) ? Result : nullptr;
}

bool ValidateGameValues(const FOperationDesc& Method, bool bResult, TConstArrayView<uint8> Data)
{
	if (Data.Num() > 1024 * 1024)
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.Append(Data.GetData(), Data.Num());
	return Contract::Project({}, Method, bResult, Bytes, [](const FString&, uint64&) { return true; });
}

FString ViewType(const UClass* Class)
{
	FString Result;
	if (IsInGameThread() && VisitParents && Class)
	{
		VisitParents(
		    [&](UClass* View, const TCHAR* Id)
		    {
			    if (View == Class && IsPublishedParent(View, EScope::World))
			    {
				    Result = Id;
			    }
		    });
	}
	return Result;
}

bool DescribeImplementation(const UClass* Class, FString& Id, FString& Scope, FVisitCallback Visit)
{
	return IsInGameThread() && DescribeClass && DescribeClass(Class, Id, Scope, Visit);
}

bool IsCurrentOwner(const UObject* Owner)
{
	return IsInGameThread() && ActiveSdkCall && Owner == ActiveSdkCall->Owner && IsValid(Owner);
}

TConstArrayView<uint8> EventInput(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId)
{
	if (!IsCurrentOwner(Owner) || !OperationId || !SignatureId)
	{
		return {};
	}
	const auto& Call = ActiveSdkCall->Incoming;
	if (!Call.Stage.Equals(TEXT("Event"), ESearchCase::CaseSensitive) ||
	    !Call.OperationId.Equals(OperationId, ESearchCase::CaseSensitive) ||
	    !Call.SignatureId.Equals(SignatureId, ESearchCase::CaseSensitive))
	{
		return {};
	}
	return Call.Input;
}

bool Invoke(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId, TConstArrayView<uint8> Input,
            TArray<uint8>& Output)
{
	Output.Reset();
	if (!OperationId || !*OperationId || !SignatureId || !*SignatureId)
	{
		return false;
	}
	return Request(Owner, {OperationId, SignatureId, TEXT("API"), Input}, Output);
}

bool Next(UObject& Owner, FString& OutError)
{
	OutError.Reset();
	if (!IsCurrentOwner(&Owner) || ActiveSdkCall->Incoming.Stage != TEXT("On"))
	{
		OutError = TEXT("Next requires the active Blueprint On receiver.");
		return false;
	}
	auto& Frame = *ActiveSdkCall;
	FReply Result;
	const auto& Call = Frame.Incoming;
	const TGuardValue<FSdkCallFrame*> Suspend(ActiveSdkCall, nullptr);
	if (!Frame.Context.Next(Call, Result, OutError))
	{
		Frame.NextError = OutError;
		return false;
	}
	return true;
}

bool Next(UObject& Owner, const TCHAR* Id, const TCHAR* Signature, TConstArrayView<uint8> Input, TArray<uint8>& Output)
{
	Output.Reset();
	if (!IsCurrentOwner(&Owner) || !Id || !Signature)
	{
		return false;
	}
	auto& Frame = *ActiveSdkCall;
	const auto& Incoming = Frame.Incoming;
	if (Incoming.Stage != TEXT("On") || !Incoming.OperationId.Equals(Id, ESearchCase::CaseSensitive) ||
	    !Incoming.SignatureId.Equals(Signature, ESearchCase::CaseSensitive))
	{
		return false;
	}
	FReply Reply;
	const TGuardValue<FSdkCallFrame*> Suspend(ActiveSdkCall, nullptr);
	if (!Frame.Context.Next({Id, Signature, TEXT("On"), Input}, Reply, Frame.NextError))
	{
		return false;
	}
	Output = MoveTemp(Reply.Output);
	return true;
}

FArguments::FArguments(uint64 Target)
{
	Add(Target);
}

bool FArguments::ReserveField(int32 Size)
{
	constexpr int32 MaxRequestBytes = 1024 * 1024;
	bValid = bValid && Size >= 0 && Size <= MaxRequestBytes - Bytes.Num();
	return bValid;
}

void FArguments::AddText(const FString& Text)
{
	constexpr int32 MaxSdkTextBytes = 4096;
	if (!bValid || Text.Len() > MaxSdkTextBytes)
	{
		bValid = false;
		return;
	}
	const FTCHARToUTF8 UTF8(*Text, Text.Len());
	if (UTF8.Length() > MaxSdkTextBytes || (UTF8.Length() && std::memchr(UTF8.Get(), 0, UTF8.Length())))
	{
		bValid = false;
		return;
	}
	Add(static_cast<uint32>(UTF8.Length()));
	if (ReserveField(UTF8.Length()) && UTF8.Length())
	{
		Bytes.Append(reinterpret_cast<const uint8*>(UTF8.Get()), UTF8.Length());
	}
}

void FArguments::AddAlias(const UObject* Owner, const FString& Alias, const TCHAR* Type)
{
	if (!bValid || Alias.IsEmpty() || !Type || !*Type)
	{
		bValid = false;
		return;
	}
	FArguments Lookup;
	Lookup.AddText(Alias);
	Lookup.AddText(Type);
	TArray<uint8> Output;
	uint64 Token = 0;
	if (!Lookup.bValid ||
	    !Request(Owner, {TEXT("FindObject"), TEXT("umf.sdk.v1"), TEXT("SDK"), Lookup.Bytes}, Output) ||
	    !Read(Output, Token) || !Token)
	{
		bValid = false;
		return;
	}
	Add(Token);
}

bool FArguments::Call(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId,
                      TArray<uint8>& Output) const
{
	Output.Reset();
	return bValid && Mod::Env::Invoke(Owner, OperationId, SignatureId, Bytes, Output);
}
} // namespace Mod::Env
