// Copyright (c) 2026 Nelaric Contributors
/** @file ModReflection.h
 * @brief Defines native SDK access to reflected object views.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "UObject.h"

#include <algorithm>
#include <bit>
#include <concepts>
#include <span>
#include <tuple>
#include <variant>
#include <vector>

/// Flags on an SDK property declared in the native Mod.
enum class EPropertyFlags : uint8
{
	/// No special persistence rule is applied to this property.
	None,
	/// Allows selection by the save-game archive.
	SaveGame,
	/// Skips the property when writing persistent state.
	Transient
};

/// The selection of fields to persist in an SDK archive.
enum class EModArchive : uint8
{
	/// Includes all fields eligible for persistence.
	AllPersistent,
	/// Includes fields selected by the SaveGame property flag.
	SaveGame
};

/// A value in the native SDK reflection type system.
using FModValue = std::variant<std::monostate, bool, int8, uint8, int16, uint16, int32, uint32, int64, uint64, float,
                               double, FString, TStrongObjectPtr<UObject>, TWeakObjectPtr<UObject>>;

namespace Mod::Native
{
/** @brief Provides reference support for the native author SDK.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> struct TReference
{
	/// Flag consulted when handling strong in the reference.
	static constexpr bool Strong = false;
	/// Flag consulted when handling weak in the reference.
	static constexpr bool Weak = false;
};

/** @brief Provides reference support for the native author SDK.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> struct TReference<TStrongObjectPtr<T>>
{
	/// Flag consulted when handling strong in the reference.
	static constexpr bool Strong = std::derived_from<T, UObject>;
	/// Flag consulted when handling weak in the reference.
	static constexpr bool Weak = false;
	/// Type used for reference in the native author SDK.
	using Target = T;
};

/** @brief Provides reference support for the native author SDK.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> struct TReference<TWeakObjectPtr<T>>
{
	/// Flag consulted when handling strong in the reference.
	static constexpr bool Strong = false;
	/// Flag consulted when handling weak in the reference.
	static constexpr bool Weak = std::derived_from<T, UObject>;
	/// Type used for reference in the native author SDK.
	using Target = T;
};

/** @brief Handles to value for the native author SDK.
 * @param Value Input supplied for the native author SDK.
 * @tparam T Value type carried or operated on by this template.
 * @return Mod value result for to value.
 */
template <class T> FModValue ToValue(const T& Value)
{
	if constexpr (TReference<T>::Strong)
	{
		return TStrongObjectPtr<UObject>(Value);
	}
	else if constexpr (TReference<T>::Weak)
	{
		return TWeakObjectPtr<UObject>(Value);
	}
	else
	{
		static_assert(
		    requires { FModValue(std::in_place_type<T>, Value); }, "Unsupported native SDK reflected value type");
		return FModValue(std::in_place_type<T>, Value);
	}
}

/** @brief Returns the from value associated with the native author SDK.
 * @param Value Mod value supplied to the native author SDK.
 * @param Out Destination for the operation result.
 * @tparam T Value type carried or operated on by this template.
 * @return True on success, or false when the operation cannot complete.
 */
template <class T> bool FromValue(FModValue Value, T& Out)
{
	if constexpr (TReference<T>::Strong || TReference<T>::Weak)
	{
		using Base = std::conditional_t<TReference<T>::Strong, TStrongObjectPtr<UObject>, TWeakObjectPtr<UObject>>;
		if (const auto* Ref = std::get_if<Base>(&Value))
		{
			if constexpr (TReference<T>::Strong)
			{
				auto Cast = std::dynamic_pointer_cast<typename TReference<T>::Target>(*Ref);
				if (*Ref && !Cast)
				{
					return false;
				}
				Out = std::move(Cast);
			}
			else
			{
				auto Pinned = Ref->lock();
				auto Cast = std::dynamic_pointer_cast<typename TReference<T>::Target>(Pinned);
				if (Pinned && !Cast)
				{
					return false;
				}
				Out = Cast;
			}
			return true;
		}
	}
	else if (auto* Field = std::get_if<T>(&Value))
	{
		Out = std::move(*Field);
		return true;
	}
	return false;
}

/** @brief Type traits for a reflected data-member pointer.
 * @tparam T Member-pointer type examined by the reflection binder.
 */
template <class T> struct TMember;
/** @brief Extracts the declaring class and type of a reflected member.
 * @tparam C Class declaring the reflected field.
 * @tparam T Value type of that field.
 */
template <class C, class T> struct TMember<T C::*>
{
	/// Class that owns the reflected member.
	using Owner = C;
	/// Value type stored in the reflected member.
	using Type = T;
};

/** @brief Traits used to bind a reflected member-function pointer.
 * @tparam T Member-function pointer type exposed to native reflection.
 */
template <class T> struct TMethod;
/** @brief Describes parameter and result types for a reflected method.
 * @tparam C Class declaring the reflected method.
 * @tparam R Value returned by the method.
 * @tparam A Parameter types accepted by value or const reference.
 */
template <class C, class R, class... A> struct TMethod<R (C::*)(A...)>
{
	/// Class that owns the reflected method.
	using Owner = C;
	/// Value type returned by the reflected method.
	using Result = R;
	/// Decayed argument types stored while dispatching an invocation.
	using Arguments = std::tuple<std::remove_cvref_t<A>...>;
	static_assert(((!std::is_reference_v<A> || std::is_const_v<std::remove_reference_t<A>>) && ...),
	              "Reflected functions accept values or const references");
	static_assert(!std::is_reference_v<R>, "Reflected functions return values");
};
/** @brief Provides method support for the native author SDK.
 * @tparam C Owning class of the member being described.
 * @tparam R Result type produced by the underlying callable.
 * @tparam A Argument types forwarded to the selected callable.
 */
template <class C, class R, class... A> struct TMethod<R (C::*)(A...) const> : TMethod<R (C::*)(A...)>
{
};
/** @brief Provides method support for the native author SDK.
 * @tparam C Owning class of the member being described.
 * @tparam R Result type produced by the underlying callable.
 * @tparam A Argument types forwarded to the selected callable.
 */
template <class C, class R, class... A> struct TMethod<R (C::*)(A...) noexcept> : TMethod<R (C::*)(A...)>
{
};
/** @brief Provides method support for the native author SDK.
 * @tparam C Owning class of the member being described.
 * @tparam R Result type produced by the underlying callable.
 * @tparam A Argument types forwarded to the selected callable.
 */
template <class C, class R, class... A> struct TMethod<R (C::*)(A...) const noexcept> : TMethod<R (C::*)(A...)>
{
};

/** @brief Invokes the object for the native author SDK.
 * @param Object Object supplied for the current operation.
 * @param Values Values supplied for the current operation.
 * @tparam Method Method type or value selected by the caller.
 * @tparam T Value type carried or operated on by this template.
 * @tparam I I type or value selected by the caller.
 * @return Mod value result for invoke.
 */
template <auto Method, class T, std::size_t... I>
FModValue Invoke(T& Object, std::span<const FModValue> Values, std::index_sequence<I...>)
{
	using Traits = TMethod<decltype(Method)>;
	typename Traits::Arguments Args;
	if (Values.size() != sizeof...(I) || !(FromValue(Values[I], std::get<I>(Args)) && ...))
	{
		throw FError{UMF_ExtensionInvalid};
	}
	if constexpr (std::is_void_v<typename Traits::Result>)
	{
		(Object.*Method)(std::get<I>(Args)...);
		return {};
	}
	else
	{
		return ToValue((Object.*Method)(std::get<I>(Args)...));
	}
}

/** @brief Handles value kind for the native author SDK.
 * @tparam T Value type carried or operated on by this template.
 * @return Computed result for value kind.
 */
template <class T> uint8 ValueKind()
{
	return static_cast<uint8>(ToValue(T{}).index());
}
} // namespace Mod::Native

/// Type-safe access to one declared Mod property.
struct FProperty
{
	/// Name by which this record is identified in the native author SDK.
	FStringView Name;
	/// Records the flags selected for the property.
	EPropertyFlags Flags;
	/// Records the value kind selected for the property.
	uint8 ValueKind;
	/// Callback through which the property performs read.
	FModValue (*Read)(const UObject&);
	/// Callback through which the property performs write.
	bool (*Write)(UObject&, FModValue);
	/// Callback through which the property performs default.
	FModValue (*Default)();
};

/// The checked invocation entry for one declared Mod function.
struct UFunction
{
	/// Name by which this record is identified in the native author SDK.
	FStringView Name;
	/// Collection of parameters tracked by the function.
	std::vector<uint8> Parameters;
	/// Records the result kind selected for the function.
	uint8 ResultKind;
	/// Callback through which the function performs invoke.
	FModValue (*Invoke)(UObject&, std::span<const FModValue>);
};

/// Describes native Mod fields and functions and their declared inheritance.
class UStruct
{
public:
	/** @brief Gets this descriptor's source name.
	 * @return Text result for name.
	 */
	FStringView GetName() const
	{
		return Name;
	}
	/** @brief Returns the SDK base descriptor, if any.
	 * @return Struct result for super struct.
	 */
	const UStruct* GetSuperStruct() const
	{
		return Super;
	}
	/** @brief Lists fields declared directly here.
	 * @return The properties selected for the native author SDK.
	 */
	std::span<const FProperty> GetProperties() const
	{
		return Properties;
	}
	/** @brief Lists functions declared directly here.
	 * @return The functions selected for the native author SDK.
	 */
	std::span<const UFunction> GetFunctions() const
	{
		return Functions;
	}

	/** @brief Finds a reflected Mod field by exact name.
	 * @param Member Member supplied for the current operation.
	 * @return Property result for property.
	 */
	const FProperty* FindProperty(FStringView Member) const
	{
		for (const auto& Property : Properties)
		{
			if (Property.Name == Member)
			{
				return &Property;
			}
		}
		return Super ? Super->FindProperty(Member) : nullptr;
	}

	/** @brief Finds a reflected Mod function by exact name.
	 * @param Member Member supplied for the current operation.
	 * @return Function result for function.
	 */
	const UFunction* FindFunction(FStringView Member) const
	{
		for (const auto& Function : Functions)
		{
			if (Function.Name == Member)
			{
				return &Function;
			}
		}
		return Super ? Super->FindFunction(Member) : nullptr;
	}

protected:
	/** @brief Initializes a struct for the native author SDK.
	 * @param InName In name supplied for the current operation.
	 * @param InSuper In super supplied for the current operation.
	 */
	UStruct(FStringView InName, const UStruct* InSuper) : Name(InName), Super(InSuper)
	{
	}
	/// Collection of properties tracked by the struct.
	std::vector<FProperty> Properties;
	/// Collection of functions tracked by the struct.
	std::vector<UFunction> Functions;

private:
	/// Name by which this record is identified in the native author SDK.
	FStringView Name;
	/// Address of the super accessed through the struct.
	const UStruct* Super;
};

/// A native object descriptor or public game behavior descriptor.
class UClass : public UStruct
{
public:
	/** @brief Creates an immutable descriptor once generated declarations are
	 * added.
	 * @param Name Name supplied for the current operation.
	 * @param Super Super supplied for the current operation.
	 * @param bPublicGameView Whether to apply the public game view behavior.
	 */
	UClass(FStringView Name, const UClass* Super, bool bPublicGameView = false)
	    : UStruct(Name, Super), bGameView(bPublicGameView)
	{
	}

	/** @brief Reports whether this descriptor describes a public game behavior.
	 * @return True when the game view condition holds.
	 */
	bool IsGameView() const
	{
		return bGameView;
	}

	/** @brief Tests inheritance within the SDK type graph.
	 * @param Base Base used to resolve paths or positions for this operation.
	 * @return True when the child of condition holds.
	 */
	bool IsChildOf(const UClass& Base) const
	{
		for (const UStruct* Type = this; Type; Type = Type->GetSuperStruct())
		{
			if (Type == &Base)
			{
				return true;
			}
		}
		return false;
	}

public:
	/** @brief Adds the property in the class.
	 * @param Name Name supplied for the current operation.
	 * @param Flags Flags supplied for the current operation.
	 * @tparam Member Member type or value selected by the caller.
	 */
	template <auto Member> void AddProperty(FStringView Name, EPropertyFlags Flags)
	{
		using Traits = Mod::Native::TMember<decltype(Member)>;
		using T = typename Traits::Type;
		using Owner = typename Traits::Owner;
		static_assert(!std::is_const_v<T> && !std::is_array_v<T>);
		if (FindProperty(Name) || IsGameView() ||
		    (Flags == EPropertyFlags::SaveGame &&
		     (Mod::Native::TReference<T>::Strong || Mod::Native::TReference<T>::Weak)))
		{
			throw Mod::Native::FError{UMF_ExtensionInvalid};
		}
		Properties.push_back({Name, Flags, Mod::Native::ValueKind<T>(),
		                      [](const UObject& Object) -> FModValue
		                      {
			                      const auto* Typed = dynamic_cast<const Owner*>(&Object);
			                      if (!Typed)
			                      {
				                      throw Mod::Native::FError{UMF_ExtensionScope};
			                      }
			                      return Mod::Native::ToValue(Typed->*Member);
		                      },
		                      [](UObject& Object, FModValue Value)
		                      {
			                      auto* Typed = dynamic_cast<Owner*>(&Object);
			                      return Typed && Mod::Native::FromValue(std::move(Value), Typed->*Member);
		                      },
		                      []() -> FModValue
		                      {
			                      if constexpr (std::default_initializable<Owner>)
			                      {
				                      const Owner Defaults{};
				                      return Mod::Native::ToValue(Defaults.*Member);
			                      }
			                      return {};
		                      }});
	}

	/** @brief Adds the function in the class.
	 * @param Name Name supplied for the current operation.
	 * @tparam Method Method type or value selected by the caller.
	 */
	template <auto Method> void AddFunction(FStringView Name)
	{
		using Traits = Mod::Native::TMethod<decltype(Method)>;
		using Owner = typename Traits::Owner;
		using Result = typename Traits::Result;
		using Args = typename Traits::Arguments;
		if (IsGameView() || std::ranges::any_of(Functions, [Name](const auto& Entry) { return Entry.Name == Name; }))
		{
			throw Mod::Native::FError{UMF_ExtensionInvalid};
		}
		const auto Indices = std::make_index_sequence<std::tuple_size_v<Args>>();
		auto Types = []<std::size_t... I>(std::index_sequence<I...>)
		{ return std::vector<uint8>{Mod::Native::ValueKind<std::tuple_element_t<I, Args>>()...}; };
		Functions.push_back({Name, Types(Indices),
		                     []()
		                     {
			                     if constexpr (std::is_void_v<Result>)
			                     {
				                     return uint8{0};
			                     }
			                     else
			                     {
				                     return Mod::Native::ValueKind<Result>();
			                     }
		                     }(),
		                     [](UObject& Object, std::span<const FModValue> Values) -> FModValue
		                     {
			                     auto* Typed = dynamic_cast<Owner*>(&Object);
			                     if (!Typed)
			                     {
				                     throw Mod::Native::FError{UMF_ExtensionScope};
			                     }
			                     return Mod::Native::Invoke<Method>(
			                         *Typed, Values, std::make_index_sequence<std::tuple_size_v<Args>>{});
		                     }});
	}

private:
	/// Flag consulted when handling game view in the class.
	bool bGameView;
};

inline const UClass& UObject::StaticClass()
{
	static const UClass Type("UObject", nullptr);
	return Type;
}

inline const UClass& UObject::GetClass() const
{
	return StaticClass();
}
