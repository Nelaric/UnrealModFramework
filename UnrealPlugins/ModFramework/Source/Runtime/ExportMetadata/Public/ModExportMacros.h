// Copyright (c) 2026 Nelaric Contributors
/** @file ModExportMacros.h
 * @brief Source markers for Mod class, API, event, and hook declarations.
 *
 * @details The export tools read API and Event metadata and generate
 * Hook dispatch from the marked method.
 * Use explicit Unreal reflection macros when reflection is required.
 * @details Part of the ExportMetadata module.
 */
#pragma once

// RATIONALE: Generated source copies call the original body during
// metadata bootstrap, before the generated dispatcher is available.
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
#if __has_include("Host/ModFrameworkHookDispatch.h")
#include "Host/ModFrameworkHookDispatch.h"
#endif
/** @brief Marks the dispatcher expression consumed by the Hook source tool.
 * @param Dispatcher Dispatcher expression preserved in the generated Hook
 * source.
 */
#define UMF_SOURCE_HOOK_CALL(Dispatcher) Dispatcher
#endif

/** @brief Exports direct instance methods of the following class or forward
 * declaration.
 * @param ... ExportPublic (default), ExportPrivate, or both. Fields are
 * never exported.
 * @details The declaration tools merge equivalent markers and diagnose
 * conflicts and missing definitions. Explicit method metadata takes
 * precedence.
 */
#define MOD_EXPORT_CLASS(...)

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

/// Implements internal checks for source export metadata.
namespace Mod::ExportMetadata::Private
{
// RATIONALE: Macro stringification folds runs of whitespace to a single
// space, so a successful match only needs to skip one separator.
/** @brief Returns the consume hook token associated with the ExportMetadata
 * module.
 * @param Text Text supplied for the current operation.
 * @param Token Token supplied for the current operation.
 * @return True on success, or false when the operation cannot complete.
 */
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

// Validate field spelling and uniqueness at compile time, including during
// bootstrap. Header analysis resolves compatibility names and export IDs.
/** @brief Reports whether the ExportMetadata module has valid hook fields.
 * @param Text Text supplied for the current operation.
 * @return True when the valid hook fields condition holds.
 */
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
			constexpr const char* Flags[]{"NoPre", "NoOn", "NoPost", "AllowWrap", "AllowModifyResult"};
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
 * @param ... NoPre, NoOn and NoPost disable their respective stages.
 * AllowWrap permits an On continuation. AllowModifyResult permits Post
 * replacement. CompatibleNames lists former names. Each field is unique.
 */
#define MOD_EXPORT_HOOK(...)                                                                                           \
	static_assert(::Mod::ExportMetadata::Private::HasValidHookFields("" #__VA_ARGS__),                                 \
	              "MOD_EXPORT_HOOK accepts NoPre, NoOn, NoPost, AllowWrap, AllowModifyResult and CompatibleNames = "   \
	              "(...) once each");
