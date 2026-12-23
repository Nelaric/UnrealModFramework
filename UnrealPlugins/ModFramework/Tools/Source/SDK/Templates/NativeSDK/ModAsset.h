// Copyright (c) 2026 Nelaric Contributors
/** @file ModAsset.h
 * @brief Typed asset declarations and receiver-local views for the WASM SDK.
 */
#pragma once

#include "UObject.h"

#include <functional>
#include <map>

// Opaque engine types can be used as tags without projecting any methods.
class UTexture2D;
class UStaticMesh;
class USkeletalMesh;
class UMaterialInterface;
class USoundBase;
class UAnimSequence;
class UDataAsset;
class UWorld;
class UUserWidget;
class UActorComponent;
class AActor;

namespace Mod::Native
{
/// Owned by the activation, never shared between guest receivers.
using FAssetContinuations = std::map<uint64, std::function<void(uint64)>>;
/** @brief Access pending asset completions.
 * @return The current instance's callback table.
 */
FAssetContinuations& AssetContinuations();

/** @brief Map a guest type tag to the reflected spelling used by the adapter.
 * @tparam T An engine tag or an SDK-provided object type.
 * @return Short reflected type name from the SDK's Clang compiler.
 */
template <class T> constexpr FStringView AssetType()
{
	constexpr FStringView Signature = __PRETTY_FUNCTION__;
	constexpr auto Start = Signature.find("T = ") + 4;
	constexpr auto End = Signature.find_first_of(";]", Start);
	constexpr auto Qualified = Signature.substr(Start, End - Start);
	constexpr auto Scope = Qualified.rfind("::");
	constexpr auto Name = Scope == FStringView::npos ? Qualified : Qualified.substr(Scope + 2);
	return Name.size() > 1 && (Name[0] == 'U' || Name[0] == 'A') && Name[1] >= 'A' && Name[1] <= 'Z' ? Name.substr(1)
	                                                                                                 : Name;
}

/** @brief Operate on a live host slot.
 * @param Operation Lease or request operation.
 * @param Handle Receiver and object or request ticket.
 * @return False for an expired or foreign handle.
 */
inline bool AssetStatus(FStringView Operation, FGameHandle Handle)
{
	if (!Handle || !FCallFrame::Current || FCallFrame::Current->World.Session != Handle.Context)
	{
		return false;
	}
	FBytes Data;
	PutText(Data, Operation);
	Put(Data, Handle.Object);
	return Request<uint64>(Wire::AssetCall, Data) != 0;
}

/// Cancellable request scoped to the receiver that started it.
struct FAssetRequest
{
	/// Receiver and request token, both assigned by the host.
	FGameHandle Handle;

	/** @brief Cancel an outstanding load and forget the guest callback.
	 * @return True if the host cancelled a live ticket.
	 */
	bool Cancel() const
	{
		if (!AssetStatus("Cancel", Handle))
		{
			return false;
		}
		AssetContinuations().erase(Handle.Object);
		return true;
	}
};

/** @brief An object or class resolved by the host.
 * @tparam T Requested asset type or base class.
 * @tparam IsClass True when the view denotes a class.
 */
template <class T, bool IsClass> class TAssetView
{
	/// Shared leases release once, with scope shutdown as the final backstop.
	struct FLease
	{
		FGameHandle Handle;
		explicit FLease(FGameHandle InHandle) : Handle(InHandle)
		{
		}
		~FLease()
		{
			AssetStatus("Release", Handle);
		}
	};

	FGameHandle Handle;
	std::shared_ptr<FLease> Lease;

public:
	/// Empty view for a failed or absent reference.
	TAssetView() = default;
	/** @brief Wrap a token issued in the current callback.
	 * @param Id Token or zero on load failure.
	 * @param bRetained Whether the host granted an explicit lease.
	 */
	TAssetView(uint64 Id, bool bRetained) : Handle{CurrentWorld().Session, Id}
	{
		if (Id && bRetained)
		{
			Lease = std::make_shared<FLease>(Handle);
		}
	}
	/// Return the token for generated argument marshalling.
	FGameHandle GetHandle() const
	{
		return Handle;
	}
	/** @brief Check the receiver and actual UE object.
	 * @return True while this view is usable in the active callback.
	 */
	bool IsValid() const
	{
		return AssetStatus("Valid", Handle);
	}
	/// True for a nonempty result.
	explicit operator bool() const
	{
		return IsValid();
	}
	/// Release this view's share of the explicit load.
	void Release()
	{
		Lease.reset();
		Handle = {};
	}
	/// Pass an exported type through its ordinary object parameter.
	operator TGameObject<T>() const
	    requires(!IsClass && requires { T::GameTypeId; })
	{
		return TGameObject<T>(Handle);
	}
};

/** @brief A static source declaration. Construction never calls the host.
 * @tparam T Engine tag or game type.
 * @tparam IsClass Whether to use the Blueprint's generated class.
 * @tparam Soft Whether loading requires an explicit request.
 */
template <class T, bool IsClass, bool Soft> class TAssetReference
{
	FString Path;

	uint64 Query(FStringView Operation, FStringView Base = {}) const
	{
		if (IsNull())
		{
			return 0;
		}
		FBytes Input;
		PutText(Input, Operation);
		Put(Input, uint8((IsClass ? 1 : 0) | (Soft ? 2 : 0)));
		PutText(Input, GetType());
		PutText(Input, Path);
		if (Operation == "IsChildOf")
		{
			PutText(Input, Base);
		}
		return Request<uint64>(Wire::AssetCall, Input);
	}

public:
	/// Loaded object or class of this declaration.
	using FView = TAssetView<T, IsClass>;
	/// Null reference.
	TAssetReference() = default;
	/** @brief Declare a dependency using a literal copied from the editor.
	 * @tparam N Source byte count including the terminator.
	 * @param Source The author asset path.
	 */
	template <size_t N> explicit TAssetReference(const char (&Source)[N]) : Path(Source, N - 1)
	{
	}
	/// Return the original author path.
	FStringView GetPath() const
	{
		return Path;
	}
	/// Return the static target type.
	static constexpr FStringView GetType()
	{
		return AssetType<T>();
	}
	/** @brief Inspect the declaration without contacting the host.
	 * @return True for an empty asset path.
	 */
	bool IsNull() const
	{
		return Path.empty();
	}
	/** @brief Inspect residency without loading or pinning.
	 * @return True for a resident object of the expected type.
	 */
	bool IsLoaded() const
	{
		return Query("Get") != 0;
	}
	/** @brief Check the current target.
	 * @return True for a live target matching the declared type.
	 */
	bool IsValid() const
	{
		return IsLoaded();
	}
	/// Obtain a non-owning view without starting a load.
	FView Get() const
	{
		return FView(Query("Get"), false);
	}
	/// Allow direct use of hard references in generated operations.
	FGameHandle GetHandle() const
	    requires(!Soft)
	{
		return Get().GetHandle();
	}
	/// Pass a hard reference when an exported object type is expected.
	operator TGameObject<T>() const
	    requires(!Soft && !IsClass && requires { T::GameTypeId; })
	{
		return TGameObject<T>(GetHandle());
	}
	/// Load the target now and retain it for the lifetime of the view.
	FView LoadSynchronous() const
	    requires(Soft)
	{
		return FView(Query("LoadSynchronous"), true);
	}
	/** @brief Schedule a load on the host.
	 * @tparam F Callable accepting one view, empty on failure.
	 * @param Callback Invoked in a fresh receiver frame.
	 * @return A cancellable request. A rejected request has a zero ticket.
	 */
	template <class F>
	FAssetRequest LoadAsync(F Callback) const
	    requires(Soft)
	{
		const uint64 Ticket = Query("LoadAsync");
		if (Ticket)
		{
			AssetContinuations().emplace(Ticket,
			                             [Done = std::move(Callback)](uint64 Id) mutable { Done(FView(Id, true)); });
		}
		return {{CurrentWorld().Session, Ticket}};
	}
	/** @brief Inspect the loaded target class.
	 * @tparam Base Expected ancestor.
	 * @return False if unloaded or unrelated.
	 */
	template <class Base>
	bool IsChildOf() const
	    requires(IsClass)
	{
		return Query("IsChildOf", AssetType<Base>()) != 0;
	}
};

/// Generated object inputs accept existing game aliases and typed assets.
class FAssetArgument
{
	FString Alias;
	FGameHandle Handle;
	bool bAsset = false;

public:
	FAssetArgument(FStringView Name) : Alias(Name)
	{
	}
	FAssetArgument(const char* Name) : Alias(Name)
	{
	}
	FAssetArgument(const FString& Name) : Alias(Name)
	{
	}
	template <class T>
	    requires requires(const T& Value) { Value.GetHandle(); }
	FAssetArgument(const T& Value) : Handle(Value.GetHandle()), bAsset(true)
	{
	}
	/** @brief Resolve an approved alias or use the receiver's asset.
	 * @param Type Published type of the object argument.
	 * @return A token scoped to this receiver, or zero for an expired view.
	 */
	uint64 Token(FStringView Type) const
	{
		if (bAsset)
		{
			return CurrentWorld().Session == Handle.Context ? Handle.Object : 0;
		}
		return Resolve(Wire::FindObject, Alias, Type).Object;
	}
};
} // namespace Mod::Native

/// Hard object dependency.
template <class T> using TModObjectRef = Mod::Native::TAssetReference<T, false, false>;
/// Soft object dependency.
template <class T> using TModSoftObjectRef = Mod::Native::TAssetReference<T, false, true>;
/// Hard Blueprint class dependency.
template <class T> using TModClassRef = Mod::Native::TAssetReference<T, true, false>;
/// Soft Blueprint class dependency.
template <class T> using TModSoftClassRef = Mod::Native::TAssetReference<T, true, true>;
