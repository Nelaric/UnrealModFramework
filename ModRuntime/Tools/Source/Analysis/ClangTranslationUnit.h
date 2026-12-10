// Copyright (c) 2026 Nelaric Contributors
/** @file ClangTranslationUnit.h
 * @brief Owns a libclang index together with its parsed translation unit.
 * @details Part of ModTool's shared analysis code.
 */
#pragma once

#include <clang-c/Index.h>
#include <concepts>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

/// Shares native build and analysis primitives between tool groups.
namespace Mod::Tools
{
/** @brief Defines the libclang entry points required by the analysis tool
 * groups.
 * @tparam API libclang API provider that meets the declared entry point
 * constraints.
 */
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
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param Flags Flags supplied for the current operation.
	 * @tparam API libclang API provider that meets the declared entry point
	 * constraints.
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

	/// Initializes a clang translation unit for ModTool's shared analysis code.
	ClangTranslationUnit(ClangTranslationUnit&&) noexcept = default;
	/** @brief Assigns the state of another clang translation unit.
	 * @return Reference to the operator.
	 */
	ClangTranslationUnit& operator=(ClangTranslationUnit&&) = delete;
	/** @brief Borrows the parsed AST. It may be null after a parse error.
	 * @return Cx translation unit result for get.
	 */
	CXTranslationUnit Get() const
	{
		return Unit.get();
	}
	/** @brief Returns the libclang parse status even when an AST is available.
	 * @return Cx error code result for error code.
	 */
	CXErrorCode ErrorCode() const
	{
		return Error;
	}

private:
	/// Owned index released with the clang translation unit.
	std::unique_ptr<void, decltype(&::clang_disposeIndex)> Index;
	/// Owned unit released with the clang translation unit.
	std::unique_ptr<CXTranslationUnitImpl, decltype(&::clang_disposeTranslationUnit)> Unit;
	/// Records the error selected for the clang translation unit.
	CXErrorCode Error;
};
} // namespace Mod::Tools
