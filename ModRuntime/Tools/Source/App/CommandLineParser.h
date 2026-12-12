// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLineParser.h
 * @brief Resolves one ModTool invocation and validates its command-line syntax.
 */
#pragma once

#include "CommandDefinition.h"

#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

/// Command-line validation has no dependency on project state or filesystem contents.
namespace Mod::Tools
{
/// Reports invalid CLI syntax with the corresponding help invocation.
class CommandLineError : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
};

/// Validated option values for the selected command. Text borrows argv or static defaults.
class ParsedOptions
{
public:
	/** @brief Returns a required or defaulted text, identifier, commit or enumeration value.
	 * @param Option The
	 * declared option, supplied or defaulted by the parser.
	 * @return Non-owning value valid while the original
	 * token storage lives.
	 */
	std::string_view Text(const OptionDefinition& Option) const;

	/** @brief Returns the UTF-8 input converted to a native path.
	 * @param Option The declared path option, supplied
	 * or defaulted by the parser.
	 * @return Reference to the path owned by these parsed options.
	 */
	const std::filesystem::path& Path(const OptionDefinition& Option) const;

	/** @brief Looks up an optional path.
	 * @param Option The declared optional path option.
	 * @return Pointer
	 * to the stored path, or null when it was omitted.
	 */
	const std::filesystem::path* FindPath(const OptionDefinition& Option) const;

	/** @brief Returns the values of a repeatable text option in command-line order.
	 * @param Option The declared
	 * text option.
	 * @return Owned text values suitable for passing to the business operation.
	 */
	std::vector<std::string> TextValues(const OptionDefinition& Option) const;

private:
	/// Couples the argument spelling to its validated and converted value.
	struct Entry
	{
		/// Spelling from the static command definition.
		std::string_view Name;
		/// Borrowed text or owned native path.
		std::variant<std::string_view, std::filesystem::path> Value;
	};
	/// Supplied or defaulted values, with repeated arguments retained in input order.
	std::vector<Entry> Values;

	/** @brief Finds the first occurrence of the named option.
	 * @param Name Option spelling in the command
	 * definition.
	 * @return Pointer to the value, or null when absent.
	 */
	const Entry* Find(std::string_view Name) const;

	friend class CommandLineParser;
};

/// Parsed request that can be dispatched without any further CLI syntax checks.
struct Invocation
{
	/// Selects either a global switch or the business operation.
	enum class Action
	{
		Execute,
		Help,
		Version,
	};

	/// Action selected by the invocation.
	Action RequestedAction;
	/// Group scope, when specified. The definition has static lifetime.
	const GroupDefinition* Group = nullptr;
	/// Command scope, when specified. The definition has static lifetime.
	const CommandDefinition* Command = nullptr;
	/// Values for an invocation that executes a business operation.
	ParsedOptions Options{};
};

/// Parses a UTF-8 command line using the static command definitions.
class CommandLineParser
{
public:
	/** @brief Parses the selected command or a scoped help/version switch.
	 * @param Arguments Tokens following the
	 * executable. Keep them alive while using the result.
	 * @return Scoped invocation ready for help, version or
	 * business dispatch.
	 * @throws CommandLineError if the tokens violate the selected command's syntax.
	 */
	static Invocation Parse(std::span<const std::string> Arguments);
};
} // namespace Mod::Tools
