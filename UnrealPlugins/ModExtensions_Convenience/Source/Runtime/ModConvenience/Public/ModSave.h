// Copyright (c) 2026 Nelaric Contributors
/** @file ModSave.h
 * @brief World field subscriptions and per-player UE save slots.
 */
#pragma once

#include "ModConvenienceTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

class USaveGame;

namespace Mod::Convenience
{
/// Encodes a live field into fresh storage on the game thread.
using FWriteField = TFunction<bool(UObject&, TArray<uint8>&)>;
/// Decodes without mutating the target. Empty rejects the load.
using FReadField = TFunction<FMemberAction(const TArray<uint8>&)>;

/** @brief Reads a value from the current save without creating a missing
 * entry.
 * @param Context Object selecting the save session and namespace.
 * @param Key Field name within the caller's save namespace.
 * @param Type Identity of the stored C++ type.
 * @param Bytes Receives the stored field on success.
 * @return True when a matching entry was read.
 */
MODCONVENIENCE_API bool ReadField(const UObject* Context, FName Key, const FString& Type, TArray<uint8>& Bytes);
/** @brief Updates and persists a single value, preserving the rest of the
 * selected save.
 * @param Context Object selecting the save session and namespace.
 * @param Key Field name within the caller's save namespace.
 * @param Type Identity of the stored C++ type.
 * @param Bytes Encoded bytes for the selected field.
 * @return True if the platform accepted the write.
 */
MODCONVENIENCE_API bool WriteField(const UObject* Context, FName Key, const FString& Type, TArray<uint8> Bytes);
/** @brief Subscribes one member. Decoding stages changes until the whole
 * save is valid.
 * @param Context Object selecting the save session and namespace.
 * @param Key Field name within the caller's save namespace.
 * @param Type Identity of the stored C++ type.
 * @param Address Identity of the member on this owner.
 * @param Write Encoder capturing the current member value.
 * @param Read Decoder producing a deferred assignment.
 * @return True on successful binding and initial restoration.
 */
MODCONVENIENCE_API bool BindField(UObject* Context, FName Key, const FString& Type, const void* Address,
                                  FWriteField Write, FReadField Read);

/** @brief Uses tagged struct serialization when a reflected schema is
 * available.
 * @tparam T Serializable value type.
 * @param Archive Reader or writer controlling serialization.
 * @param Value Value to read or write.
 */
template <class T> void ArchiveValue(FArchive& Archive, T& Value)
{
	if constexpr (requires { T::StaticStruct(); })
	{
		T::StaticStruct()->SerializeItem(Archive, &Value, nullptr);
	}
	else
	{
		Archive << Value;
	}
}

/** @brief Serializes a copy to leave the caller untouched on failure.
 * @tparam T Serializable value type.
 * @param Value Value to serialize.
 * @param Bytes Empty buffer receiving the encoded field.
 * @return True when serialization completed without errors.
 */
template <class T> bool Encode(const T& Value, TArray<uint8>& Bytes)
{
	FMemoryWriter Writer(Bytes, true);
	FObjectAndNameAsStringProxyArchive Archive(Writer, false);
	Archive.ArIsSaveGame = true;
	T Copy(Value);
	ArchiveValue(Archive, Copy);
	return !Writer.IsError() && !Archive.IsError();
}

/** @brief Rejects trailing data and never loads a missing object by path.
 * @tparam T Serializable value type.
 * @param Bytes Encoded bytes for the selected field.
 * @param Value Receives the result on successful decoding.
 * @return True if the entire buffer was decoded.
 */
template <class T> bool Decode(const TArray<uint8>& Bytes, T& Value)
{
	FMemoryReader Reader(Bytes, true);
	Reader.ArMaxSerializeSize = FMath::Max(1, Bytes.Num());
	FObjectAndNameAsStringProxyArchive Archive(Reader, false);
	Archive.ArIsSaveGame = true;
	ArchiveValue(Archive, Value);
	return !Reader.IsError() && !Archive.IsError() && Reader.Tell() == Reader.TotalSize();
}
} // namespace Mod::Convenience

namespace Mod
{
/** @brief Saves a serializable value under the current Mod GUID, or the
 * game's own namespace.
 * @tparam T Serializable value type.
 * @param Context Object selecting the save session and namespace.
 * @param Key Field name within the caller's save namespace.
 * @param Value Value to serialize.
 * @return True if the value was encoded and saved.
 */
template <class T> bool Save(const UObject* Context, FName Key, const T& Value)
{
	TArray<uint8> Bytes;
	return IsInGameThread() && Convenience::Encode(Value, Bytes) &&
	       Convenience::WriteField(Context, Key, Convenience::TypeName<T>(), MoveTemp(Bytes));
}

/** @brief A missing, incompatible or malformed value yields the caller's
 * default.
 * @tparam T Serializable value type.
 * @param Context Object selecting the save session and namespace.
 * @param Key Field name within the caller's save namespace.
 * @param Default Fallback for an absent or incompatible value.
 * @return Decoded value, or the supplied fallback.
 */
template <class T> T Load(const UObject* Context, FName Key, const T& Default)
{
	TArray<uint8> Bytes;
	T Value{};
	return Convenience::ReadField(Context, Key, Convenience::TypeName<T>(), Bytes) && Convenience::Decode(Bytes, Value)
	           ? MoveTemp(Value)
	           : Default;
}

/** @brief Binds at any time. Restore is immediate when the current save
 * already contains this key.
 * @tparam Owner UObject class owning the field or callback.
 * @tparam Declaring Class declaring the member.
 * @tparam T Serializable value type.
 * @param Object Owner of the persistent field.
 * @param Field Pointer to the member on the owning object.
 * @param Key Field name within the caller's save namespace.
 * @return True on successful registration or an identical binding.
 */
template <class Owner, class Declaring, class T> bool BindSaveData(Owner* Object, T Declaring::*Field, FName Key)
{
	if (!IsInGameThread() || !IsValid(Object) || !Field)
	{
		return false;
	}
	return Convenience::BindField(
	    Object, Key, Convenience::TypeName<T>(), &(Object->*Field), [Field](UObject& Live, TArray<uint8>& Bytes)
	    { return Convenience::Encode(static_cast<Owner&>(Live).*Field, Bytes); },
	    [Field](const TArray<uint8>& Bytes) -> Convenience::FMemberAction
	    {
		    T Value{};
		    if (!Convenience::Decode(Bytes, Value))
		    {
			    return {};
		    }
		    return [Field, Value = MoveTemp(Value)](UObject& Live) { static_cast<Owner&>(Live).*Field = Value; };
	    });
}

/** @brief A reusable typed key. Get and Set follow the GameInstance's
 * current save.
 * @tparam T Serializable value type.
 */
template <class T> class TSaveData
{
public:
	/// Creates an unbound key.
	TSaveData() = default;
	/** @brief Keeps a weak context and the fallback for a missing or invalid
	 * field.
	 * @param Context Object selecting the save session and namespace.
	 * @param Key Field name within the caller's save namespace.
	 * @param Default Fallback for an absent or incompatible value.
	 */
	TSaveData(const UObject* Context, FName Key, T Default = {}) : Source(Context), Id(Key), Initial(MoveTemp(Default))
	{
	}
	/** @brief Loads the stored value or returns the initial value.
	 * @return The saved value or its fallback.
	 */
	T Get() const
	{
		return Load(Source.Get(), Id, Initial);
	}
	/** @brief Writes the value and reports the platform save result.
	 * @param Value Value to serialize.
	 * @return True if the platform accepted the write.
	 */
	bool Set(const T& Value) const
	{
		return Save(Source.Get(), Id, Value);
	}

private:
	/// Supplies the namespace and GameInstance.
	TWeakObjectPtr<const UObject> Source;
	/// Stable user key.
	FName Id;
	/// Fallback for uninitialized or unreadable fields.
	T Initial{};
};

/** @brief Stores the game payload and all bound fields together using the
 * platform's save backend.
 * @param SaveGame Game payload to store alongside the bound fields.
 * @param Context Object selecting the save session and namespace.
 * @param SlotName Platform save slot name.
 * @param UserIndex Platform user owning the slot.
 * @return True if the entire save was published.
 */
MODCONVENIENCE_API bool SaveGameToSlot(const UObject* Context, USaveGame* SaveGame, const FString& SlotName,
                                       int32 UserIndex);

/** @brief Accepts both an ordinary UE save and a convenience envelope.
 * Failure leaves active fields unchanged.
 * @param Context Object selecting the save session and namespace.
 * @param SlotName Platform save slot name.
 * @param UserIndex Platform user owning the slot.
 * @return The restored UE save, or null on failure.
 */
MODCONVENIENCE_API USaveGame* LoadGameFromSlot(const UObject* Context, const FString& SlotName, int32 UserIndex);
} // namespace Mod

/// Function-body shorthand for a named member of the current UE object.
#define MOD_SAVE_DATA(Field) ::Mod::BindSaveData(this, &ThisClass::Field, TEXT(#Field))
