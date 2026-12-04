// Copyright (c) 2026 Nelaric Contributors
/** @file ModExportMacros.h
 * @brief Source markers for Mod API, event, and hook declarations.
 *
 * @details The export tools read API and Event metadata and generate
 * Hook dispatch from the marked method. A source failure also reports
 * its error to the active generated native call.
 * Use explicit Unreal reflection macros when reflection is required.
 */
#pragma once

#if defined(EXPORTMETADATA_API)
#include "ModSourceFailure.h"

#include <type_traits>
#endif

// Only generated source copies use this entry point. A metadata bootstrap executes their original bodies.
#if defined(MOD_API_BOOTSTRAP) && MOD_API_BOOTSTRAP
namespace Mod::ExportMetadata::Private
{
template <typename Object, typename Original, typename... Arguments>
decltype(auto) CallOriginal(Object&, Original&& Callable, Arguments&&... Args)
{
	return Callable(static_cast<Arguments&&>(Args)...);
}
} // namespace Mod::ExportMetadata::Private
#define UMF_SOURCE_HOOK_CALL(Dispatcher) ::Mod::ExportMetadata::Private::CallOriginal
#else
#if __has_include("Host/ModRuntimeHookDispatch.h")
#include "Host/ModRuntimeHookDispatch.h"
#endif
#define UMF_SOURCE_HOOK_CALL(Dispatcher) Dispatcher
#endif

/** @brief Marks a function as a Mod API declaration.
 *
 * @param ... Metadata tokens reserved for the export generator.
 */
#define MOD_EXPORT_API(...)

/** @brief Marks an event source or signature as a Mod event declaration.
 *
 * @param ... Metadata tokens reserved for the export generator.
 */
#define MOD_EXPORT_EVENT(...)

namespace Mod::ExportMetadata
{
/// Returns the native value and records the explicit business error.
template <typename T> constexpr T SourceFailure(const char*, [[maybe_unused]] unsigned int Code, T Value) noexcept
{
#if defined(EXPORTMETADATA_API)
	if (!std::is_constant_evaluated())
	{
		FSourceFailureScope::Record(Code);
	}
#endif
	return Value;
}
} // namespace Mod::ExportMetadata

/** @brief Marks a business failure with its native return value.
 * @param Name Stable, uppercase MOD_ERROR_* name published in the SDK.
 * @param Code Fixed numeric code in the Business domain.
 * @param Value Native failure value returned from the API.
 */
#define MOD_SOURCE_FAILURE(Name, Code, Value) ::Mod::ExportMetadata::SourceFailure(#Name, Code, Value)

namespace Mod::ExportMetadata::Private
{
// The preprocessor folds whitespace in stringified macro arguments to single spaces.
constexpr bool ConsumeHookToken(const char*& Text, const char* Token)
{
	const char* Cursor = Text;
	while (*Token)
	{
		if (*Cursor++ != *Token++)
		{
			return false;
		}
	}
	Text = *Cursor == ' ' ? Cursor + 1 : Cursor;
	return true;
}

// Bootstrap builds check field spelling and duplication. MHT validates names and IDs.
constexpr bool HasValidHookFields(const char* Text)
{
	unsigned Seen = 0;
	while (*Text)
	{
		unsigned Field = 0;
		if (ConsumeHookToken(Text, "CompatibleNames"))
		{
			Field = 1;
			if (!ConsumeHookToken(Text, "=") || !ConsumeHookToken(Text, "("))
			{
				return false;
			}
			int Depth = 1;
			while (*Text && Depth)
			{
				Depth += (*Text == '(') - (*Text == ')');
				++Text;
			}
			if (Depth)
			{
				return false;
			}
			if (*Text == ' ')
			{
				++Text;
			}
		}
		else
		{
			constexpr const char* Flags[]{"NoPre", "NoOn", "NoPost"};
			unsigned Bit = 2;
			for (const char* Flag : Flags)
			{
				if (ConsumeHookToken(Text, Flag))
				{
					Field = Bit;
					break;
				}
				Bit <<= 1;
			}
		}
		if (!Field || (Seen & Field))
		{
			return false;
		}
		Seen |= Field;
		if (*Text && (!ConsumeHookToken(Text, ",") || !*Text))
		{
			return false;
		}
	}
	return true;
}
} // namespace Mod::ExportMetadata::Private

/** @brief Marks a method for generated Pre, On and Post dispatch.
 *
 * @param ... NoPre, NoOn, NoPost, or a
 * CompatibleNames list.
 */
#define MOD_EXPORT_HOOK(...)                                                                                           \
	static_assert(::Mod::ExportMetadata::Private::HasValidHookFields("" #__VA_ARGS__),                                 \
	              "MOD_EXPORT_HOOK accepts NoPre, NoOn, NoPost and CompatibleNames = (...) once each");
