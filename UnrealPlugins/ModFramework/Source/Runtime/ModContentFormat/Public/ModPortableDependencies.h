// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableDependencies.h
 * @brief Defines the exact dependency groups consumed by the native package
 * writers.
 * @details The graph validator and the linker use the same prerequisites,
 * including implicit object edges.
 */
#pragma once

#include "ModPortableContent.h"
#include "UObject/ObjectMacros.h"

namespace ModContent
{
/** @brief Combines explicit preload dependencies with those required by
 * native object construction.
 * @param Package Package with validated signed object indices.
 * @param ExportIndex Zero-based index in Package.Exports.
 * @param Groups Four empty sets in the order defined by FPortableExport.
 * @pre The caller has validated every class, archetype, outer, superclass
 * and relocation index.
 * @post Each set contains distinct non-null package indices, with weaker
 * implied edges removed.
 * @validation The caller validates cycles over the resulting graph before
 * linking.
 */
inline void GatherDependencies(const FPortablePackage& Package, int32 ExportIndex, TSet<int32> (&Groups)[4])
{
	const FPortableExport& Object = Package.Exports[ExportIndex];
	for (int32 Group = 0; Group < 4; ++Group)
	{
		Groups[Group].Append(Object.Dependencies[Group]);
	}

	TSet<int32>& SerializeBeforeSerialize = Groups[0];
	TSet<int32>& CreateBeforeSerialize = Groups[1];
	TSet<int32>& SerializeBeforeCreate = Groups[2];
	TSet<int32>& CreateBeforeCreate = Groups[3];
	SerializeBeforeCreate.Add(Object.Class);
	SerializeBeforeCreate.Add(Object.Template);
	if (Object.Outer)
	{
		CreateBeforeCreate.Add(Object.Outer);
	}
	if (Object.Super)
	{
		CreateBeforeCreate.Add(Object.Super);
	}
	for (const FRelocation& Fixup : Object.Relocations)
	{
		if (Fixup.Kind != ERelocation::Object || Fixup.Index == 0 || Fixup.Index == ExportIndex + 1)
		{
			continue;
		}
		if (Fixup.Index > 0)
		{
			// A class binds its own CDO during initialization. Waiting on that CDO here
			// would also force the CDO to wait on its class, blocking both loads.
			const FPortableExport& Target = Package.Exports[Fixup.Index - 1];
			if ((Target.ObjectFlags & RF_ClassDefaultObject) && Target.Class == ExportIndex + 1)
			{
				continue;
			}
		}
		CreateBeforeSerialize.Add(Fixup.Index);
	}

	// Every object is created before it is serialized. Requiring its serialization
	// before our creation subsumes all the other possible edges to that object.
	for (int32 Index : SerializeBeforeCreate)
	{
		SerializeBeforeSerialize.Remove(Index);
		CreateBeforeSerialize.Remove(Index);
		CreateBeforeCreate.Remove(Index);
	}
	for (int32 Index : SerializeBeforeSerialize)
	{
		CreateBeforeSerialize.Remove(Index);
	}
	for (int32 Index : CreateBeforeCreate)
	{
		CreateBeforeSerialize.Remove(Index);
	}
}
} // namespace ModContent
