// Copyright (c) 2026 Nelaric Contributors
#include "DeclarationBinding.h"

#include "Analysis/Declarations/Ast/CursorSource.h"
#include "Analysis/Declarations/Ast/TypeResolution.h"
#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Generation/TypeIdentity.h"
#include "Analysis/Declarations/Metadata/MetadataField.h"
#include "Analysis/Declarations/Metadata/MetadataValue.h"
#include "Analysis/Declarations/Scan/Lexer.h"
#include "Analysis/Declarations/Scan/Token.h"

#include <clang-c/Index.h>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace Mod::HeaderTool
{
std::string DeclarationBinding::Field(const ExportMacro& Macro, std::string_view Name)
{
	for (const auto& Value : Macro.Fields)
	{
		if (Value.Name == Name)
		{
			return Value.Value.Text;
		}
	}
	return {};
}

namespace
{
std::optional<bool> ReadAnnotations(const ExportMacro& Macro, const std::string& Text, std::size_t Begin,
                                    std::size_t End)
{
	Detail::Lexer Lexer(Macro.File, Text, Begin, false);
	bool bReflected = false;
	bool bExportSpecifier = false;
	const auto Annotation = Macro.Name == "MOD_EXPORT_CLASS" ? "UCLASS" : "UFUNCTION";
	for (auto Token = Lexer.Read(); Token.Begin < End; Token = Lexer.Read())
	{
		if (!bExportSpecifier && Token.Kind == Detail::Token::EKind::Identifier && Token.Text.ends_with("_API") &&
		    Token.Text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string_view::npos)
		{
			// Monolithic targets expand module export specifiers to nothing.
			bExportSpecifier = true;
			continue;
		}
		// Each adjacent class marker is validated and merged separately by declaration identity.
		const bool bClassMarker = Macro.Name == "MOD_EXPORT_CLASS" && Token.Text == Macro.Name;
		if (bExportSpecifier || Token.Kind != Detail::Token::EKind::Identifier ||
		    (Token.Text != Annotation && !bClassMarker))
		{
			return std::nullopt;
		}
		bReflected = true;
		const auto Open = Lexer.Read();
		if (Open.Punctuation != '(' || Open.Begin >= End)
		{
			CursorSource::Fail(Macro, std::string("malformed ") + Annotation + " after marker.");
		}
		int Depth = 1;
		while (Depth)
		{
			const auto Next = Lexer.Read();
			if (Next.Kind == Detail::Token::EKind::End || Next.Begin >= End)
			{
				CursorSource::Fail(Macro, std::string("unterminated ") + Annotation + ".");
			}
			if (Next.Punctuation == '(')
			{
				++Depth;
			}
			if (Next.Punctuation == ')')
			{
				--Depth;
			}
		}
	}
	return bReflected;
}

bool ContainsDeclarationTokens(const ExportMacro& Macro, const Source& Source, Source::Range Group)
{
	try
	{
		const auto Text = Source.TextWithoutConditionalDirectives.substr(Group.Begin, Group.End - Group.Begin);
		return !ReadAnnotations(Macro, Text, 0, Text.size());
	}
	catch (const std::runtime_error&)
	{
		// A skipped arm may contain arbitrary tokens. Treat it as a possible declaration.
		return true;
	}
}
} // namespace

bool DeclarationBinding::CheckGap(const ExportMacro& Macro, const Source& Source, std::size_t DeclarationBegin)
{
	const auto Begin = Macro.Offset + Macro.Length;
	const auto Reflected = ReadAnnotations(Macro, Source.Text, Begin, DeclarationBegin);
	if (!Reflected)
	{
		CursorSource::Fail(Macro, Macro.Name == "MOD_EXPORT_CLASS"
		                              ? "marker must immediately precede a class declaration."
		                              : "marker must immediately precede one supported member declaration.");
	}

	for (const auto& Group : Source.ConditionalGroups)
	{
		if (Group.Begin >= Begin && Group.End <= DeclarationBegin && ContainsDeclarationTokens(Macro, Source, Group))
		{
			CursorSource::Fail(Macro,
			                   "active marker has no supported member declaration in the following conditional group.");
		}
	}
	return *Reflected;
}

void DeclarationBinding::BindSignature(GenerationModel& Model, ClangLibrary& Clang, CXCursor Method, APIExport& API)
{
	const auto RequiredAccess = API.PrivateAccess ? CX_CXXPrivate : CX_CXXPublic;
	if (Clang.clang_getCXXAccessSpecifier(Method) != RequiredAccess || Clang.clang_CXXMethod_isStatic(Method) ||
	    Clang.clang_Cursor_isVariadic(Method) || Clang.clang_CXXMethod_isDeleted(Method) ||
	    Clang.clang_Type_getCXXRefQualifier(Clang.clang_getCursorType(Method)) != CXRefQualifier_None)
	{
		const std::string Access = API.PrivateAccess ? "private" : "public";
		CursorSource::Fail(API.Macro, "require a " + Access +
		                                  ", non-static, non-deleted, non-variadic member without a ref qualifier.");
	}
	const auto FunctionType = Clang.clang_getCanonicalType(Clang.clang_getCursorType(Method));
	const auto FunctionSpelling = Clang.String(Clang.clang_getTypeSpelling(FunctionType));
	const int Exception = Clang.clang_getExceptionSpecificationType(FunctionType);
	if (FunctionSpelling.find("volatile") != std::string::npos ||
	    (Exception != CXCursor_ExceptionSpecificationKind_None &&
	     Exception != CXCursor_ExceptionSpecificationKind_BasicNoexcept))
	{
		CursorSource::Fail(API.Macro, "volatile and computed exception specifications are not supported.");
	}
	API.Name = Clang.String(Clang.clang_getCursorSpelling(Method));
	if (API.Name.starts_with("operator"))
	{
		CursorSource::Fail(API.Macro, "operator exports are not supported.");
	}
	API.DeclaringType = CursorSource::QualifiedName(Clang, Clang.clang_getCursorSemanticParent(Method));
	API.bConst = Clang.clang_CXXMethod_isConst(Method) != 0;
	API.bNoexcept = Exception == CXCursor_ExceptionSpecificationKind_BasicNoexcept;
	API.SourceSignature = API.DeclaringType + "::" + API.Name + " : " + FunctionSpelling;
	API.DeclarationUsr = Clang.String(Clang.clang_getCursorUSR(Clang.clang_getCanonicalCursor(Method)));
	API.Return = TypeResolution::ResolveType(Model, Clang, Clang.clang_getCursorResultType(Method), API, false);
	for (int I = 0; I < Clang.clang_Cursor_getNumArguments(Method); ++I)
	{
		const auto Argument = Clang.clang_Cursor_getArgument(Method, I);
		APIParameter Parameter;
		Parameter.Name = Clang.String(Clang.clang_getCursorSpelling(Argument));
		Parameter.Type = TypeResolution::ResolveType(Model, Clang, Clang.clang_getCursorType(Argument), API, true);
		API.Parameters.push_back(std::move(Parameter));
	}
}

APIExport DeclarationBinding::Bind(GenerationModel& Model, ClangLibrary& Clang, ExportMacro Macro, const Source& Source,
                                   CXCursor Method)
{
	const auto Start =
	    CursorSource::ReadExpansionPosition(Clang, Clang.clang_getRangeStart(Clang.clang_getCursorExtent(Method)));
	const bool bReflected = CheckGap(Macro, Source, Start.Offset);
	return BindMethod(Model, Clang, std::move(Macro), Method, bReflected, std::nullopt, {});
}

APIExport DeclarationBinding::BindMethod(GenerationModel& Model, ClangLibrary& Clang, ExportMacro Macro,
                                         CXCursor Method, bool bReflected, std::optional<PrivateMemberAccess> Access,
                                         std::string_view ClassScope)
{
	const auto Parent = Clang.clang_getCursorSemanticParent(Method);
	auto Scope = Field(Macro, "Scope");
	if (Scope.empty() && !ClassScope.empty())
	{
		Scope = ClassScope;
	}
	if (Scope.empty())
	{
		Scope = TypeResolution::InferExportScope(Clang, Parent, Macro);
	}
	const auto& Owner = TypeResolution::ResolveRecord(Model, Clang, Parent, Macro, {}, Scope);
	APIExport API;
	API.Owner = Owner.Identity.CppName;
	API.Module = Owner.Module;
	API.Version = Field(Macro, "ExportVersion");
	API.Scope = Owner.Identity.Scope;
	if (Field(Macro, "Thread") != "GameThread")
	{
		CursorSource::Fail(Macro, "requires GameThread for this backend.");
	}
	for (const auto& Item : Macro.Fields)
	{
		if (Item.Name == "Permissions")
		{
			for (const auto& Value : Item.Value.Items)
			{
				API.Permissions.push_back(Value.Text);
			}
		}
	}
	API.Macro = std::move(Macro);
	API.PrivateAccess = Access;
	BindSignature(Model, Clang, Method, API);
	API.bReflected = bReflected || Owner.MethodNames.contains("exec" + API.Name);
	return API;
}
} // namespace Mod::HeaderTool
