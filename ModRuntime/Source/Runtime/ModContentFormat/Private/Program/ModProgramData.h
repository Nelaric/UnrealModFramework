// Copyright (c) 2026 Nelaric Contributors
/** @file ModProgramData.h
 * @brief Bounded readers for the UE 5.6 Blueprint serialization protocol.
 */
#pragma once

#include "ModPortableContent.h"

/// Validation never resolves a UObject or interns attacker-provided names.
namespace ModContent::Program
{
class FBindings;

/// Names compare by package-local symbol and internal number.
struct FSymbol
{
	/// Position in the package name table.
	int32 Index = 0;
	/// Internal numeric suffix, zero when absent.
	int32 Number = 0;

	/** @brief Combines the two words of a package-local field identity.
	 * @return The symbol index in the upper word and its number in the lower
	 * word.
	 */
	uint64 Key() const
	{
		return (uint64(Index) << 32) | uint32(Number);
	}
};

/// One bounded reader keeps the fixup cursor aligned to the stored bytes.
class FReader
{
public:
	/** @brief Borrows a bounded range of an export and its fixups.
	 * @param Source Validated export that outlives this reader.
	 * @param Begin First export byte in the range.
	 * @param End Exclusive byte boundary relative to the export.
	 * @param First Index of the first unconsumed relocation.
	 * @pre Begin, End and First describe the same checked span.
	 */
	FReader(const FPortableExport& Source, int32 Begin, int32 End, int32 First)
	    : Data(Source.Data), Fixups(Source.Relocations), Limit(End), Position(Begin), Next(First)
	{
	}

	/** @brief Reports progress through the serialized export.
	 * @return Export-relative offset of the next byte, or the exclusive limit.
	 */
	int32 Tell() const
	{
		return Position;
	}

	/** @brief Reports progress through the relocation table.
	 * @return The next fixup index, equal to the table length when exhausted.
	 */
	int32 NextFixup() const
	{
		return Next;
	}

	/** @brief Looks ahead without advancing either cursor.
	 * @return Next data byte or INDEX_NONE at the end of the range.
	 */
	int32 Peek() const
	{
		return Position < Limit ? Data[Position] : INDEX_NONE;
	}

	/** @brief Consumes a scalar that must not change during linking.
	 * @tparam T Integral type matching the serialized width.
	 * @param Value Receives the scalar only on success.
	 * @return False if the value crosses a fixup or the end of the stream.
	 */
	template <typename T> bool Read(T& Value)
	{
		static_assert(TIsIntegral<T>::Value);
		if (!Skip(sizeof(T)))
		{
			return false;
		}
		FMemory::Memcpy(&Value, Data.GetData() + Position - sizeof(T), sizeof(T));
		return true;
	}

	/** @brief Advances past literal bytes without interpreting their value.
	 * @param Count Number of nonrelocatable bytes to skip.
	 * @return False without advancing for a negative size, overrun or fixup.
	 */
	bool Skip(int32 Count)
	{
		if (Count < 0 || Count > Limit - Position ||
		    (Fixups.IsValidIndex(Next) && Fixups[Next].Offset < Position + Count))
		{
			return false;
		}
		Position += Count;
		return true;
	}

	/** @brief Skips a property value or instruction span for separate checks.
	 * @param Count Stored byte length of the span.
	 * @return True if the range fits, contains only complete fixups and has no
	 * expanding resource markers.
	 * @failure Discard the reader because its fixup cursor may have advanced.
	 */
	bool Span(int32 Count)
	{
		if (Count < 0 || Count > Limit - Position)
		{
			return false;
		}
		const int32 End = Position + Count;
		while (Fixups.IsValidIndex(Next) && Fixups[Next].Offset < End)
		{
			const FRelocation& Fixup = Fixups[Next++];
			const int32 Width = Fixup.Kind == ERelocation::Name ? 8 : 4;
			if (Fixup.Kind == ERelocation::Resource || End - Fixup.Offset < Width)
			{
				return false;
			}
		}
		Position = End;
		return true;
	}

	/** @brief Consumes one symbolic name and its internal number.
	 * @param Value Receives both words from the matching relocation.
	 * @return True if a name relocation occupies the next eight bytes.
	 */
	bool Name(FSymbol& Value)
	{
		if (!At(ERelocation::Name, 8))
		{
			return false;
		}
		const FRelocation& Fixup = Fixups[Next++];
		Value = {Fixup.Index, Fixup.Number};
		Position += 8;
		return true;
	}

	/** @brief Consumes the single-byte placeholder at the current offset.
	 * @param Index Index of the resource expected by the native adapter.
	 * @return True if the resource occurs exactly at this cursor.
	 */
	bool Resource(int32 Index)
	{
		if (!At(ERelocation::Resource, 1) || Fixups[Next].Index != Index)
		{
			return false;
		}
		++Position;
		++Next;
		return true;
	}

	/** @brief Reads an object operand without resolving the object.
	 * @param Index Receives a signed package reference or zero for null.
	 * @return True for a four-byte object fixup or a literal null index.
	 * @failure Discard the operand and reader on an invalid literal.
	 */
	bool Object(int32& Index)
	{
		if (At(ERelocation::Object, 4))
		{
			Index = Fixups[Next++].Index;
			Position += 4;
			return true;
		}
		return Read(Index) && Index == 0;
	}

private:
	/** @brief Checks the next relocation against the current byte position.
	 * @param Kind Required symbolic operand type.
	 * @param Width Bytes the operand needs in the bounded reader.
	 * @return True if the operand fits and its fixup starts at the cursor.
	 */
	bool At(ERelocation Kind, int32 Width) const
	{
		return Width <= Limit - Position && Fixups.IsValidIndex(Next) && Fixups[Next].Offset == Position &&
		       Fixups[Next].Kind == Kind;
	}

	/// Export bytes borrowed from the validated graph.
	TConstArrayView<uint8> Data;
	/// Ordered disjoint relocation spans.
	TConstArrayView<FRelocation> Fixups;
	/// Exclusive end of the enclosing export or program.
	int32 Limit;
	/// Current byte offset relative to the export.
	int32 Position;
	/// First unconsumed relocation.
	int32 Next;
};

/// Runtime field description for local variable and nested property lookup.
struct FFieldInfo
{
	/// Symbol of this field, including array or map element fields.
	FSymbol Name;
	/// Plain field type name in the package.
	int32 Type = 0;
	/// Serialized FProperty flags.
	uint64 Flags = 0;
	/// First nested field index, INDEX_NONE on a leaf.
	int32 Inner = INDEX_NONE;
	/// Index of the value field, for maps only.
	int32 MapValue = INDEX_NONE;
};

/// A checked UStruct declaration and its yet-to-be-decoded instruction span.
struct FDeclaration
{
	/// Top-level field name to index in Fields.
	TMap<uint64, int32> Roots;
	/// Owned field descriptions, including nested container fields.
	TArray<FFieldInfo> Fields;
	/// Start of the encoded program within the export.
	int32 Begin = 0;
	/// Exclusive byte offset immediately following the encoded program.
	int32 End = 0;
	/// Index of the first potential fixup in the instruction span.
	int32 FirstFixup = 0;
	/// In-memory byte count after expanding symbolic operands.
	int32 VMSize = 0;
	/// UFunction flags, zero on other UStruct objects.
	uint32 FunctionFlags = 0;
	/// Number of call parameters excluding the return value.
	int32 Parameters = 0;
	/// Non-transient struct initializer operands, including fixed arrays.
	int32 Members = 0;
	/// Numbered property identity of the optional return value.
	TOptional<uint64> ReturnParameter;
	/// Direct event graph target of a stub, or null.
	int32 EventGraph = 0;
	/// VM offset of a direct event graph call.
	int32 Entry = 0;
	/// Valid top-level instruction boundaries, excluding EX_EndOfScript.
	TBitArray<> Statements;
};

/// Package-local table, keyed by one-based export reference.
using FDeclarations = TMap<int32, FDeclaration>;

/** @brief Resolves the class of an operand without touching live objects.
 * @param Package Graph owning the source tables and returned text.
 * @param Reference Signed import or export reference, or zero for null.
 * @pre ValidateGraph has checked the reference and its class index.
 * @return A class name borrowed from Package, empty for a null reference.
 */
FStringView ClassOf(const FPortablePackage& Package, int32 Reference);

/** @brief Recognizes declaration kinds that can contain function code.
 * @param ClassName Serialized class name of the referenced object.
 * @return True for a function, delegate function or sparse delegate
 * function.
 */
bool IsFunction(FStringView ClassName);

/** @brief Identifies objects using the class declaration protocol.
 * @param ClassName Serialized class name of the referenced object.
 * @return True for Class or a generated class type.
 */
bool IsClass(FStringView ClassName);

/** @brief Recognizes supported structure declaration kinds.
 * @param ClassName Serialized class name of the referenced object.
 * @return True for script, user-defined or generated structs and property
 * bags.
 */
bool IsStruct(FStringView ClassName);

/** @brief Extracts type declarations and exact bytecode ranges.
 * @param Package Package whose symbolic indices were checked by the caller.
 * @param Out Receives package-local declarations in export index order.
 * @param Error First diagnostic on failure.
 * @return False on an invalid declaration. Discard Out on failure.
 */
bool ReadDeclarations(const FPortablePackage& Package, FDeclarations& Out, FString& Error);

/** @brief Validates Kismet instructions using checked package declarations.
 * @param Package Package owning Declarations.
 * @param Declarations Receives VM instruction boundaries for branch checks.
 * @param Error First diagnostic on failure.
 * @param Bindings Optional host signatures for SDK validation.
 * @return True if all expressions and static transfers are valid.
 */
bool CheckInstructions(const FPortablePackage& Package, FDeclarations& Declarations, FString& Error,
                       FBindings* Bindings);
} // namespace ModContent::Program
