// Copyright (c) 2026 Nelaric Contributors
/** @file ClangTranslationUnit.h */
#pragma once

#include <clang-c/Index.h>
#include <concepts>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::Tools
{
/// Defines the libclang entry points required by the analysis tool groups.
template <typename API>
concept ClangTranslationUnitApi = requires(const API& Clang, CXIndex Index, CXTranslationUnit Unit) {
	{ Clang.clang_createIndex(0, 0) } -> std::same_as<CXIndex>;
	Clang.clang_disposeIndex(Index);
	Clang.clang_disposeTranslationUnit(Unit);
	{
		Clang.clang_parseTranslationUnit2FullArgv(Index, nullptr, nullptr, 0, nullptr, 0, 0, &Unit)
	} -> std::same_as<CXErrorCode>;
};

/** @brief Owns a libclang translation unit and the index that created it.
 * @pre Keep the library loaded until this object and its handles are gone.
 * @details The unit is destroyed before the index. Get returns a borrowed
 * handle. Check ErrorCode after construction to detect a failed parse.
 */
class ClangTranslationUnit
{
public:
	/**
	 * @brief Parses full compiler arguments using a private index.
	 * @pre The owning libclang library must outlive this translation unit.
	 */
	template <ClangTranslationUnitApi API>
	ClangTranslationUnit(const API& Clang, std::span<const std::string> Arguments, unsigned Flags)
	    : Index(Clang.clang_createIndex(0, 0), Clang.clang_disposeIndex),
	      Unit(nullptr, Clang.clang_disposeTranslationUnit)
	{
		if (!Index)
		{
			throw std::runtime_error("Cannot create a libclang translation unit index.");
		}
		std::vector<const char*> Argv;
		Argv.reserve(Arguments.size());
		for (const auto& Argument : Arguments)
		{
			Argv.push_back(Argument.c_str());
		}
		CXTranslationUnit Parsed = nullptr;
		Error = Clang.clang_parseTranslationUnit2FullArgv(Index.get(), nullptr, Argv.data(),
		                                                  static_cast<int>(Argv.size()), nullptr, 0, Flags, &Parsed);
		Unit.reset(Parsed);
	}

	ClangTranslationUnit(ClangTranslationUnit&&) noexcept = default;
	ClangTranslationUnit& operator=(ClangTranslationUnit&&) = delete;
	/// Borrows the parsed AST. It may be null after a parse error.
	CXTranslationUnit Get() const
	{
		return Unit.get();
	}
	/// Returns the libclang parse status even when an AST is available.
	CXErrorCode ErrorCode() const
	{
		return Error;
	}

private:
	std::unique_ptr<void, decltype(&::clang_disposeIndex)> Index;
	std::unique_ptr<CXTranslationUnitImpl, decltype(&::clang_disposeTranslationUnit)> Unit;
	CXErrorCode Error;
};
} // namespace Mod::Tools
