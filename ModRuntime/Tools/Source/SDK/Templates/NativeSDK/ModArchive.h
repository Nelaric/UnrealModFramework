// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchive.h */
#pragma once

#include "ModReflection.h"

namespace Mod::Native
{
namespace Archive
{
inline constexpr uint32 Version = 1;
inline constexpr std::size_t Limit = 1024 * 1024;
inline constexpr std::size_t MaxFields = 1024;
using FBytes = std::vector<uint8>;

inline void Append(FBytes& Out, std::span<const uint8> Bytes)
{
	if (Out.size() > Limit || Bytes.size() > Limit - Out.size())
	{
		throw FError{UMF_ExtensionInvalid};
	}
	Out.insert(Out.end(), Bytes.begin(), Bytes.end());
}

template <class T> void WriteNumber(FBytes& Out, T Value)
{
	using Bits = std::conditional_t<
	    sizeof(T) == 1, uint8,
	    std::conditional_t<sizeof(T) == 2, uint16, std::conditional_t<sizeof(T) == 4, uint32, uint64>>>;
	Bits Wire = std::bit_cast<Bits>(Value);
	std::array<uint8, sizeof(T)> Bytes{};
	for (auto& Byte : Bytes)
	{
		Byte = static_cast<uint8>(Wire);
		Wire >>= 8;
	}
	Append(Out, Bytes);
}

/// Reads bounded values from a borrowed versioned archive buffer.
class FReader
{
public:
	explicit FReader(std::span<const uint8> Data) : Bytes(Data)
	{
		if (Bytes.size() > Limit)
		{
			throw FError{UMF_ExtensionInvalid};
		}
	}

	std::span<const uint8> Read(std::size_t Count)
	{
		if (Count > Bytes.size())
		{
			throw FError{UMF_ExtensionInvalid};
		}
		const auto Value = Bytes.first(Count);
		Bytes = Bytes.subspan(Count);
		return Value;
	}

	template <class T> T Number()
	{
		using Bits = std::conditional_t<
		    sizeof(T) == 1, uint8,
		    std::conditional_t<sizeof(T) == 2, uint16, std::conditional_t<sizeof(T) == 4, uint32, uint64>>>;
		uint64 Wire = 0;
		std::size_t Shift = 0;
		for (const uint8 Byte : Read(sizeof(T)))
		{
			Wire |= uint64(Byte) << Shift;
			Shift += 8;
		}
		return std::bit_cast<T>(static_cast<Bits>(Wire));
	}

	FStringView String()
	{
		const auto Value = Read(Number<uint32>());
		return {reinterpret_cast<const char*>(Value.data()), Value.size()};
	}

	bool Empty() const
	{
		return Bytes.empty();
	}

private:
	std::span<const uint8> Bytes;
};

inline void WriteString(FBytes& Out, FStringView Value)
{
	if (Value.size() > Limit)
	{
		throw FError{UMF_ExtensionInvalid};
	}
	WriteNumber(Out, static_cast<uint32>(Value.size()));
	Append(Out, {reinterpret_cast<const uint8*>(Value.data()), Value.size()});
}

inline FBytes WriteValue(const FModValue& Value)
{
	FBytes Out;
	std::visit(
	    [&Out](const auto& Field)
	    {
		    using T = std::decay_t<decltype(Field)>;
		    if constexpr (std::is_same_v<T, FString>)
		    {
			    WriteString(Out, Field);
		    }
		    else if constexpr (std::is_same_v<T, bool>)
		    {
			    WriteNumber(Out, static_cast<uint8>(Field));
		    }
		    else if constexpr (std::is_arithmetic_v<T>)
		    {
			    WriteNumber(Out, Field);
		    }
	    },
	    Value);
	return Out;
}

template <std::size_t I = 1> FModValue ReadValue(uint8 Kind, FReader& In)
{
	using T = std::variant_alternative_t<I, FModValue>;
	if (I == Kind)
	{
		if constexpr (std::is_same_v<T, FString>)
		{
			return FString(In.String());
		}
		else if constexpr (std::is_same_v<T, bool>)
		{
			const auto Value = In.Number<uint8>();
			if (Value > 1)
			{
				throw FError{UMF_ExtensionInvalid};
			}
			return Value != 0;
		}
		else
		{
			return In.Number<T>();
		}
	}
	if constexpr (!std::is_same_v<T, FString>)
	{
		return ReadValue<I + 1>(Kind, In);
	}
	throw FError{UMF_ExtensionInvalid};
}

inline bool IsPersistent(const FProperty& Property, EModArchive Mode)
{
	return Property.Flags != EPropertyFlags::Transient &&
	       (Mode == EModArchive::AllPersistent || Property.Flags == EPropertyFlags::SaveGame) &&
	       Property.ValueKind <= ValueKind<FString>();
}

inline void CheckArchive(const UObject& Object, EModArchive Mode)
{
	if (Object.GetClass().IsGameView() || (Mode != EModArchive::AllPersistent && Mode != EModArchive::SaveGame))
	{
		throw FError{UMF_ExtensionDenied};
	}
}
} // namespace Archive

/** @brief Encodes selected persistent values for a Mod-owned object.
 * @param Mode SaveGame selects save properties; AllPersistent widens it.
 * @details The versioned archive records the mode and reflected class.
 */
inline Archive::FBytes Serialize(const UObject& Object, EModArchive Mode = EModArchive::SaveGame)
{
	using namespace Archive;
	CheckArchive(Object, Mode);
	std::vector<const FProperty*> Fields;
	for (const UStruct* Type = &Object.GetClass(); Type; Type = Type->GetSuperStruct())
	{
		for (const auto& Field : Type->GetProperties())
		{
			if (IsPersistent(Field, Mode))
			{
				Fields.push_back(&Field);
			}
		}
	}
	if (Fields.size() > MaxFields)
	{
		throw FError{UMF_ExtensionInvalid};
	}
	FBytes Out;
	WriteNumber(Out, Version);
	WriteNumber(Out, static_cast<uint8>(Mode));
	WriteString(Out, Object.GetClass().GetName());
	WriteNumber(Out, static_cast<uint32>(Fields.size()));
	for (const auto* Field : Fields)
	{
		WriteString(Out, Field->Name);
		WriteNumber(Out, Field->ValueKind);
		const FBytes Value = WriteValue(Field->Read(Object));
		WriteNumber(Out, static_cast<uint32>(Value.size()));
		Append(Out, Value);
	}
	return Out;
}

/** @brief Restores matching persistent fields from a versioned archive.
 * @details Checks the version, mode and class before parsing the fields.
 * Fields absent from the current schema or mode are skipped. Matching
 * values are parsed before setters run. If a setter fails, earlier field
 * writes can remain applied.
 * @throws FError for invalid or incompatible data or a rejected write.
 */
inline void Deserialize(UObject& Object, std::span<const uint8> Bytes, EModArchive Mode = EModArchive::SaveGame)
{
	using namespace Archive;
	CheckArchive(Object, Mode);
	FReader Input(Bytes);
	const auto& Class = Object.GetClass();
	if (Input.Number<uint32>() != Version || Input.Number<uint8>() != static_cast<uint8>(Mode) ||
	    Input.String() != Class.GetName())
	{
		throw FError{UMF_ExtensionSignature};
	}
	const auto Count = Input.Number<uint32>();
	if (Count > MaxFields)
	{
		throw FError{UMF_ExtensionInvalid};
	}
	std::vector<FStringView> Names;
	std::vector<std::pair<const FProperty*, FModValue>> Pending;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const FStringView Name = Input.String();
		const uint8 Kind = Input.Number<uint8>();
		FReader Value(Input.Read(Input.Number<uint32>()));
		if (std::ranges::find(Names, Name) != Names.end())
		{
			throw FError{UMF_ExtensionInvalid};
		}
		Names.push_back(Name);
		if (const auto* Field = Class.FindProperty(Name); Field && IsPersistent(*Field, Mode))
		{
			if (Kind != Field->ValueKind)
			{
				throw FError{UMF_ExtensionSignature};
			}
			Pending.emplace_back(Field, ReadValue(Kind, Value));
			if (!Value.Empty())
			{
				throw FError{UMF_ExtensionInvalid};
			}
		}
	}
	if (!Input.Empty())
	{
		throw FError{UMF_ExtensionInvalid};
	}
	for (auto& [Field, Value] : Pending)
	{
		if (!Field->Write(Object, std::move(Value)))
		{
			throw FError{UMF_ExtensionInvalid};
		}
	}
}
} // namespace Mod::Native
