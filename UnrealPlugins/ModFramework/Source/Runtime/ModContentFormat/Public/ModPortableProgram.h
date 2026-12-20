// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableProgram.h
 * @brief Checks external Kismet references against the author SDK.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

/// Cross-checks used by the editor after portable content encoding.
namespace ModContent
{
struct FPortableContent;

/** @brief Matches script operands to the authenticated host contract.
 * @param Content Same immutable graph that just passed EncodeContent.
 * @param Contract Complete SDK host content contract.
 * @param Error Receives the first diagnostic on failure.
 * @pre Graph order, indices and fixup locations are already validated.
 * @validation Checks statically bound native calls, argument counts,
 * struct initializer arity and native field paths in the SDK snapshot.
 * @return False for unknown schema versions or unresolved bindings.
 */
MODCONTENTFORMAT_API bool ValidateProgramBindings(const FPortableContent& Content, const FJsonObject& Contract,
                                                  FString& Error);
} // namespace ModContent
