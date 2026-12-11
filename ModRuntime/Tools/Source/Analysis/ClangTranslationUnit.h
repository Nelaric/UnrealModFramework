// Copyright (c) 2026 Nelaric Contributors
/** @file ClangTranslationUnit.h
 * @brief Owns a libclang index together with its parsed translation unit.
 * @details Part of ModTool's shared analysis code.
 */
#pragma once

#include <clang-c/Index.h>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

/// Shares native build and analysis primitives between tool groups.
namespace Mod::Tools
{
/// Borrows the entry points used to parse and release ASTs from one libclang library.
struct ClangTranslationUnitApi
{
	/// Creates an index to own the parsed translation unit.
	decltype(&::clang_createIndex) CreateIndex;
	/// Releases an index created by the same library.
	decltype(&::clang_disposeIndex) DisposeIndex;
	/// Parses a translation unit from a complete compiler command line.
	decltype(&::clang_parseTranslationUnit2FullArgv) Parse;
	/// Releases a translation unit parsed by the same library.
	decltype(&::clang_disposeTranslationUnit) DisposeTranslationUnit;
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
	 * @pre All entry points in Clang come from the same loaded library, which
	 * must outlive this translation unit.
	 * @param Clang Entry points used to parse and release this unit.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param Flags Flags supplied for the current operation.
	 * @throws std::runtime_error if libclang cannot create the index.
	 */
	ClangTranslationUnit(const ClangTranslationUnitApi& Clang, std::span<const std::string> Arguments, unsigned Flags)
	    : Index(Clang.CreateIndex(0, 0), Clang.DisposeIndex), Unit(nullptr, Clang.DisposeTranslationUnit)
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
		Error = Clang.Parse(Index.get(), nullptr, Argv.data(), static_cast<int>(Argv.size()), nullptr, 0, Flags, &Parsed);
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
