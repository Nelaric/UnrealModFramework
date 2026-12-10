// Copyright (c) 2026 Nelaric Contributors
/** @file ModReflection.h */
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
	None,
	SaveGame,
	Transient
};

/// The selection of fields to persist in an SDK archive.
enum class EModArchive : uint8
{
	AllPersistent,
	SaveGame
};

/// A value in the native SDK reflection type system.
using FModValue = std::variant<std::monostate, bool, int8, uint8, int16, uint16, int32, uint32, int64, uint64, float,
                               double, FString, TStrongObjectPtr<UObject>, TWeakObjectPtr<UObject>>;

namespace Mod::Native
{
template <class T> struct TReference
{
	static constexpr bool Strong = false;
	static constexpr bool Weak = false;
};

template <class T> struct TReference<TStrongObjectPtr<T>>
{
	static constexpr bool Strong = std::derived_from<T, UObject>;
	static constexpr bool Weak = false;
	using Target = T;
};

template <class T> struct TReference<TWeakObjectPtr<T>>
{
	static constexpr bool Strong = false;
	static constexpr bool Weak = std::derived_from<T, UObject>;
	using Target = T;
};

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

template <class T> struct TMember;
template <class C, class T> struct TMember<T C::*>
{
	using Owner = C;
	using Type = T;
};

template <class T> struct TMethod;
template <class C, class R, class... A> struct TMethod<R (C::*)(A...)>
{
	using Owner = C;
	using Result = R;
	using Arguments = std::tuple<std::remove_cvref_t<A>...>;
	static_assert(((!std::is_reference_v<A> || std::is_const_v<std::remove_reference_t<A>>) && ...),
	              "Reflected functions accept values or const references");
	static_assert(!std::is_reference_v<R>, "Reflected functions return values");
};
template <class C, class R, class... A> struct TMethod<R (C::*)(A...) const> : TMethod<R (C::*)(A...)>
{
};
template <class C, class R, class... A> struct TMethod<R (C::*)(A...) noexcept> : TMethod<R (C::*)(A...)>
{
};
template <class C, class R, class... A> struct TMethod<R (C::*)(A...) const noexcept> : TMethod<R (C::*)(A...)>
{
};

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

template <class T> uint8 ValueKind()
{
	return static_cast<uint8>(ToValue(T{}).index());
}
} // namespace Mod::Native

/// Type-safe access to one declared Mod property.
struct FProperty
{
	FStringView Name;
	EPropertyFlags Flags;
	uint8 ValueKind;
	FModValue (*Read)(const UObject&);
	bool (*Write)(UObject&, FModValue);
	FModValue (*Default)();
};

/// The checked invocation entry for one declared Mod function.
struct UFunction
{
	FStringView Name;
	std::vector<uint8> Parameters;
	uint8 ResultKind;
	FModValue (*Invoke)(UObject&, std::span<const FModValue>);
};

/// Describes native Mod fields and functions and their declared inheritance.
class UStruct
{
public:
	/// Gets this descriptor's source name.
	FStringView GetName() const
	{
		return Name;
	}
	/// Returns the SDK base descriptor, if any.
	const UStruct* GetSuperStruct() const
	{
		return Super;
	}
	/// Lists fields declared directly here.
	std::span<const FProperty> GetProperties() const
	{
		return Properties;
	}
	/// Lists functions declared directly here.
	std::span<const UFunction> GetFunctions() const
	{
		return Functions;
	}

	/// Finds a reflected Mod field by exact name.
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

	/// Finds a reflected Mod function by exact name.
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
	UStruct(FStringView InName, const UStruct* InSuper) : Name(InName), Super(InSuper)
	{
	}
	std::vector<FProperty> Properties;
	std::vector<UFunction> Functions;

private:
	FStringView Name;
	const UStruct* Super;
};

/// A native object descriptor or public game behavior descriptor.
class UClass : public UStruct
{
public:
	/// Creates an immutable descriptor once generated declarations are added.
	UClass(FStringView Name, const UClass* Super, bool bPublicGameView = false)
	    : UStruct(Name, Super), bGameView(bPublicGameView)
	{
	}

	/// Reports whether this descriptor describes a public game behavior.
	bool IsGameView() const
	{
		return bGameView;
	}

	/// Tests inheritance within the SDK type graph.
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
