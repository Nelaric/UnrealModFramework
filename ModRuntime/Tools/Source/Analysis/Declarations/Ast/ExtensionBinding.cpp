// Copyright (c) 2026 Nelaric Contributors
#include "ExtensionBinding.h"

#include "Analysis/Declarations/Ast/CursorSource.h"
#include "Analysis/Declarations/Ast/DeclarationBinding.h"
#include "Analysis/Declarations/Ast/TypeResolution.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Generation/ModuleInput.h"
#include "Analysis/Declarations/Files/Path.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <vector>
#include <utility>

namespace Mod::HeaderTool
{
namespace
{
std::string Field(const ExportMacro& Macro, const char* Key)
{
	const auto It = std::ranges::find(Macro.Fields, Key, &MetadataField::Name);
	return It == Macro.Fields.end() ? std::string{} : It->Value.Text;
}

std::string MemberSlug(std::string_view Name)
{
	std::string Result;
	for (std::size_t Index = 0; Index < Name.size(); ++Index)
	{
		const unsigned char Letter = Name[Index];
		const bool bWordStart =
		    Index > 0 && std::isupper(Letter) &&
		    (std::islower(static_cast<unsigned char>(Name[Index - 1])) ||
		     (Index + 1 < Name.size() && std::islower(static_cast<unsigned char>(Name[Index + 1]))));
		if (bWordStart && Result.back() != '-')
		{
			Result += '-';
		}
		Result += Letter == '_' ? '-' : static_cast<char>(std::tolower(Letter));
	}
	return Result;
}

std::string StructLayout(ClangLibrary& Clang, CXType Type, int Depth, int& Count)
{
	if (Depth == 8 || Type.kind != CXType_Record)
	{
		return {};
	}
	struct FWalk
	{
		ClangLibrary* Clang;
		std::vector<CXCursor> Fields;
		bool HasStaticStruct = false;
		bool HasBase = false;
	} Walk{&Clang, {}};
	const auto Record = Clang.clang_getTypeDeclaration(Type);
	Clang.clang_visitChildren(
	    Record,
	    [](CXCursor Cursor, CXCursor, CXClientData Data)
	    {
		    auto& Walk = *static_cast<FWalk*>(Data);
		    if (Cursor.kind == CXCursor_FieldDecl)
		    {
			    Walk.Fields.push_back(Cursor);
		    }
		    Walk.HasBase |= Cursor.kind == CXCursor_CXXBaseSpecifier;
		    Walk.HasStaticStruct |= Cursor.kind == CXCursor_CXXMethod &&
		                            Walk.Clang->String(Walk.Clang->clang_getCursorSpelling(Cursor)) == "StaticStruct";
		    return CXChildVisit_Continue;
	    },
	    &Walk);
	if (!Walk.HasStaticStruct || Walk.HasBase || Walk.Fields.empty())
	{
		return {};
	}
	std::string Layout = "{";
	for (const auto Field : Walk.Fields)
	{
		if (++Count > 128 || Clang.clang_getCXXAccessSpecifier(Field) != CX_CXXPublic)
		{
			return {};
		}
		const auto FieldType = Clang.clang_getCanonicalType(Clang.clang_getCursorType(Field));
		std::string Shape;
		switch (FieldType.kind)
		{
		case CXType_Bool:
			Shape = "BoolProperty";
			break;
		case CXType_Float:
			Shape = "FloatProperty";
			break;
		case CXType_Double:
			Shape = "DoubleProperty";
			break;
		case CXType_Int:
			Shape = "IntProperty";
			break;
		case CXType_LongLong:
			Shape = "Int64Property";
			break;
		case CXType_Char_U:
		case CXType_UChar:
			Shape = "ByteProperty";
			break;
		case CXType_Record:
			Shape = StructLayout(Clang, FieldType, Depth + 1, Count);
			break;
		default:
			return {};
		}
		if (Shape.empty())
		{
			return {};
		}
		Layout += Clang.String(Clang.clang_getCursorSpelling(Field)) + ":" + Shape + ";";
	}
	return Layout + "}";
}

bool BindProjected(GenerationModel& Model, ClangLibrary& Clang, CXCursor Member, Extension& Entry)
{
	const auto& Macro = Entry.Macro;
	if (Clang.clang_Cursor_getNumArguments(Member) != 1)
	{
		return false;
	}
	const auto ReadType = [&](CXType Type)
	{
		Type = Clang.clang_getCanonicalType(Type);
		return Type.kind == CXType_LValueReference ? Clang.clang_getCanonicalType(Clang.clang_getPointeeType(Type))
		                                           : Type;
	};
	const auto InputCursor = Clang.clang_Cursor_getArgument(Member, 0);
	const auto Input = ReadType(Clang.clang_getCursorType(InputCursor));
	if (Input.kind != CXType_Record && Input.kind != CXType_Pointer)
	{
		return false;
	}
	const auto Result = Clang.clang_getCanonicalType(Clang.clang_getCursorResultType(Member));
	const auto Name = [&](CXType Type)
	{
		if (Type.kind == CXType_Pointer)
		{
			Type = Clang.clang_getCanonicalType(Clang.clang_getPointeeType(Type));
		}
		return CursorSource::QualifiedName(Clang, Clang.clang_getTypeDeclaration(Type));
	};
	const auto PayloadName = Name(Input);
	if (PayloadName.empty() || Clang.clang_getCXXAccessSpecifier(Member) != CX_CXXPublic ||
	    Clang.clang_CXXMethod_isStatic(Member) || Clang.clang_CXXMethod_isConst(Member) ||
	    Clang.clang_Cursor_isVariadic(Member) || Clang.clang_CXXMethod_isDeleted(Member) ||
	    Clang.clang_Type_getCXXRefQualifier(Clang.clang_getCursorType(Member)) != CXRefQualifier_None ||
	    Result.kind != CXType_Void)
	{
		CursorSource::Fail(Macro, "expected a public one-payload World member with a matching Hook result.");
	}
	const auto Requested = Field(Macro, "PayloadType");
	if (!Requested.empty() && Requested != PayloadName)
	{
		CursorSource::Fail(Macro, "the reflected payload type must match the declared member.");
	}
	Entry.PayloadCpp = PayloadName;
	Entry.SourceSignature = Clang.String(Clang.clang_getTypeSpelling(Clang.clang_getCursorType(Member)));
	if (Input.kind == CXType_Record)
	{
		const auto Original = Clang.clang_getCanonicalType(Clang.clang_getCursorType(InputCursor));
		if (Original.kind == CXType_LValueReference && !Clang.clang_isConstQualifiedType(Input))
		{
			CursorSource::Fail(Macro, "struct inputs require a value or a const reference.");
		}
		int FieldCount = 0;
		Entry.PayloadLayout = StructLayout(Clang, Input, 0, FieldCount);
		if (Entry.PayloadLayout.empty())
		{
			CursorSource::Fail(Macro, "struct payload fields must be reflected scalars or nested value structs.");
		}
		Entry.PayloadKind = "Struct";
	}
	else
	{
		const auto Class =
		    Clang.clang_getTypeDeclaration(Clang.clang_getCanonicalType(Clang.clang_getPointeeType(Input)));
		auto& Type = TypeResolution::ResolveRecord(Model, Clang, Class, Macro, Entry.Module);
		if (Type.Identity.Scope != "World")
		{
			CursorSource::Fail(Macro, "object payloads require a generated World view.");
		}
		Entry.PayloadKind = "Object";
		Entry.PayloadTypeId = Type.Identity.Id;
		Entry.PayloadHeader = Type.HeaderInclude;
	}
	return true;
}

std::string_view HookScalar(ClangLibrary& Clang, CXType Type)
{
	Type = Clang.clang_getCanonicalType(Type);
	switch (Type.kind)
	{
	case CXType_Bool:
		return "bool";
	case CXType_Char_S:
	case CXType_SChar:
		return "int8";
	case CXType_Char_U:
	case CXType_UChar:
		return "uint8";
	case CXType_Short:
		return "int16";
	case CXType_UShort:
		return "uint16";
	case CXType_Int:
		return "int32";
	case CXType_UInt:
		return "uint32";
	case CXType_Long:
		return Clang.clang_Type_getSizeOf(Type) == 8 ? "int64" : "int32";
	case CXType_ULong:
		return Clang.clang_Type_getSizeOf(Type) == 8 ? "uint64" : "uint32";
	case CXType_LongLong:
		return "int64";
	case CXType_ULongLong:
		return "uint64";
	case CXType_Float:
		return "float";
	case CXType_Double:
		return "double";
	default:
		return {};
	}
}

[[noreturn]] void FailHookAt(const ExportMacro& Macro, ClangLibrary& Clang, CXCursor Cursor, const std::string& Reason)
{
	CXFile File = nullptr;
	unsigned Line = 0, Column = 0;
	Clang.clang_getExpansionLocation(Clang.clang_getCursorLocation(Cursor), &File, &Line, &Column, nullptr);
	if (File && Line && Column)
	{
		auto Location = Macro;
		Location.File = Path::PathFromUtf8(Clang.String(Clang.clang_getFileName(File)));
		Location.Line = Line;
		Location.Column = Column;
		CursorSource::Fail(Location, Reason);
	}
	CursorSource::Fail(Macro, Reason);
}

void BindHook(ClangLibrary& Clang, const Source& Source, CXCursor Member, Extension& Entry,
              bool bAllowHeaderDefinitions)
{
	const auto& Macro = Entry.Macro;
	if (Member.kind != CXCursor_CXXMethod)
	{
		CursorSource::Fail(Macro, "Hook must immediately precede its member declaration.");
	}
	const auto Start =
	    CursorSource::ReadExpansionPosition(Clang, Clang.clang_getRangeStart(Clang.clang_getCursorExtent(Member)));
	DeclarationBinding::CheckGap(Macro, Source, Start.Offset);
	const auto Qualified = Entry.Owner + "::" + Entry.Name;
	if (Clang.clang_CXXMethod_isConst(Member))
	{
		FailHookAt(Macro, Clang, Member, "automatic Hook '" + Qualified + "' requires a non-const method.");
	}
	if (Clang.clang_CXXMethod_isStatic(Member))
	{
		FailHookAt(Macro, Clang, Member, "static method '" + Qualified + "' has no World source object for the Hook.");
	}
	if (Clang.clang_Cursor_isVariadic(Member))
	{
		FailHookAt(Macro, Clang, Member,
		           "the variadic arguments of '" + Qualified + "' cannot be encoded by the Hook SDK.");
	}
	if (!bAllowHeaderDefinitions && Clang.clang_isCursorDefinition(Member))
	{
		FailHookAt(Macro, Clang, Member, "automatic Hook '" + Qualified + "' requires a source-file definition.");
	}
	const auto Return = Clang.clang_getCursorResultType(Member);
	Entry.HookReturn = Clang.clang_getCanonicalType(Return).kind == CXType_Void ? "void" : HookScalar(Clang, Return);
	if (Entry.HookReturn.empty())
	{
		FailHookAt(Macro, Clang, Member,
		           "return type '" + Clang.String(Clang.clang_getTypeSpelling(Return)) + "' of '" + Qualified +
		               "' cannot be encoded by the Hook SDK.");
	}
	for (int Index = 0; Index < Clang.clang_Cursor_getNumArguments(Member); ++Index)
	{
		const auto Parameter = Clang.clang_Cursor_getArgument(Member, Index);
		const auto Type = Clang.clang_getCursorType(Parameter);
		const auto Scalar = HookScalar(Clang, Type);
		if (Scalar.empty())
		{
			const auto Name = Clang.String(Clang.clang_getCursorSpelling(Parameter));
			const auto Label = std::to_string(Index + 1) + (Name.empty() ? "" : " ('" + Name + "')");
			FailHookAt(Macro, Clang, Parameter,
			           "parameter " + Label + " of '" + Qualified + "' has type '" +
			               Clang.String(Clang.clang_getTypeSpelling(Type)) +
			               "', which cannot be encoded by the Hook SDK.");
		}
		Entry.HookArguments.emplace_back(Scalar);
	}
	Entry.Scalar = Entry.HookReturn;
	Entry.SourceSignature =
	    Qualified + " : " +
	    Clang.String(Clang.clang_getTypeSpelling(Clang.clang_getCanonicalType(Clang.clang_getCursorType(Member))));
	Entry.DefinitionUsr = Clang.String(Clang.clang_getCursorUSR(Member));
	if (Entry.DefinitionUsr.empty())
	{
		CursorSource::Fail(Macro, "cannot identify the automatic Hook's C++ declaration.");
	}
	for (const auto& Field : Macro.Fields)
	{
		for (const auto& Item : Field.Value.Items)
		{
			if (Field.Name == "AllowedStages")
			{
				Entry.bPre |= Item.Text == "Pre";
				Entry.bPost |= Item.Text == "Post";
				Entry.bOn |= Item.Text == "On";
			}
			else if (Field.Name == "AllowedOperations")
			{
				constexpr std::string_view Operations[]{"ModifyInputs", "Cancel", "ModifyResult", "Wrap", "Replace"};
				const auto Operation = std::ranges::find(Operations, Item.Text);
				if (Operation == std::end(Operations))
				{
					CursorSource::Fail(Macro, "unsupported Hook operation.");
				}
				Entry.Operations |= static_cast<std::uint8_t>(1u << std::distance(std::begin(Operations), Operation));
			}
		}
	}
}

void BindEvent(GenerationModel& Model, ClangLibrary& Clang, const Source& Source, CXCursor Member, Extension& Entry)
{
	const auto& Macro = Entry.Macro;
	if (Member.kind != CXCursor_CXXMethod)
	{
		CursorSource::Fail(Macro, "Event requires an explicit member signature anchor.");
	}
	const auto Start =
	    CursorSource::ReadExpansionPosition(Clang, Clang.clang_getRangeStart(Clang.clang_getCursorExtent(Member)));
	DeclarationBinding::CheckGap(Macro, Source, Start.Offset);
	APIExport Signature;
	Signature.Macro = Macro;
	Signature.Module = Entry.Module;
	if (!BindProjected(Model, Clang, Member, Entry))
	{
		DeclarationBinding::BindSignature(Model, Clang, Member, Signature);
	}
	const auto PublishRule = Field(Macro, "PublishRule");
	if (Field(Macro, "SourceScope") != "World" || (PublishRule != "Immediate" && PublishRule != "NextTick") ||
	    (Entry.PayloadKind.empty() &&
	     (Signature.bConst || Signature.Parameters.size() != 1 ||
	      !IsExtensionScalar(Signature.Parameters[0].Type.Public) || Signature.Return.Kind != APIType::EKind::Void ||
	      !Field(Macro, "PayloadType").empty())))
	{
		CursorSource::Fail(Macro, "this Event backend requires a World void member with a single scalar argument.");
	}
	Entry.bQueued = PublishRule == "NextTick";
	Entry.bImmediateUnsubscribe = Field(Macro, "UnsubscribeRule") == "Immediate";
	if (Entry.PayloadKind.empty())
	{
		Entry.Scalar = Signature.Parameters[0].Type.Public;
		Entry.SourceSignature = Signature.SourceSignature;
	}
	Entry.PublishPermission = Field(Macro, "PublishPermission");
}

void BindEventHostMember(ClangLibrary& Clang, CXCursor Member, Extension& Entry)
{
	const auto& Macro = Entry.Macro;
	auto& Host = Entry.HostMember;
	Host.Endpoint = Field(Macro, "HostEndpoint");
	if (Host.Endpoint.empty())
	{
		return;
	}
	const auto FunctionType = Clang.clang_getCanonicalType(Clang.clang_getCursorType(Member));
	const int Exception = Clang.clang_getExceptionSpecificationType(FunctionType);
	if (Clang.clang_isCursorDefinition(Member) ||
	    Clang.String(Clang.clang_getTypeSpelling(FunctionType)).find("volatile") != std::string::npos ||
	    (Exception != CXCursor_ExceptionSpecificationKind_None &&
	     Exception != CXCursor_ExceptionSpecificationKind_BasicNoexcept))
	{
		CursorSource::Fail(Macro,
		                   "'HostEndpoint' requires a declaration without a body, volatile, or computed noexcept.");
	}
	const auto TypeSpelling = [&](CXType Type)
	{ return Clang.String(Clang.clang_getTypeSpelling(Clang.clang_getCanonicalType(Type))); };
	Host.ParameterType = TypeSpelling(Clang.clang_getCursorType(Clang.clang_Cursor_getArgument(Member, 0)));
	Host.ReturnType = TypeSpelling(Clang.clang_getCursorResultType(Member));
	Host.bNoexcept = Exception == CXCursor_ExceptionSpecificationKind_BasicNoexcept;
	Host.CommitPayload = Field(Macro, "HostCommitPayload");
}
} // namespace

void BindExtension(GenerationModel& Model, ClangLibrary& Clang, const Source& Source, ExportMacro Macro,
                   CXCursor Member)
{
	const auto Parent = Clang.clang_getCursorSemanticParent(Member);
	const auto Location = CursorSource::ReadExpansionPosition(Clang, Clang.clang_getCursorLocation(Parent), true);
	const auto* Module = TypeResolution::OwnerModule(Model.Input, Location.File);
	const auto Owner = CursorSource::QualifiedName(Clang, Parent);
	if (!Module || Location.File != Macro.File || (Macro.File.extension() != ".h" && Macro.File.extension() != ".hpp"))
	{
		CursorSource::Fail(Macro, "an extension requires a declaration in its host header.");
	}
	const auto Identity =
	    TypeResolution::DiscoverIdentity(Model, Clang, Parent, Macro, Location.File, Module->Name, "World", false);
	Extension Entry;
	Entry.Location =
	    Path::PathToUtf8(Macro.File) + ":" + std::to_string(Macro.Line) + ":" + std::to_string(Macro.Column);
	Entry.bHook = Macro.Name == "MOD_EXPORT_HOOK";
	Entry.Version = Field(Macro, "ExportVersion");
	Entry.bAuthorityOnly = Field(Macro, "Authority") != "Any";
	Entry.Name = Clang.String(Clang.clang_getCursorSpelling(Member));
	Entry.Owner = Owner;
	const auto Reflected =
	    Model.Input.Reflection.find({Clang.String(Clang.clang_getCursorSpelling(Parent)), Location.File});
	if (Reflected != Model.Input.Reflection.end())
	{
		Entry.ReflectedOwnerPath = Reflected->second.Path;
	}
	Entry.Module = Module->Name;
	Entry.Header = Module->HeaderInclude(Macro.File);
	if (Entry.Owner.empty() || Entry.Name.empty() ||
	    Entry.Owner.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:") !=
	        std::string::npos ||
	    Entry.Name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") !=
	        std::string::npos)
	{
		CursorSource::Fail(Macro, "extension owners and members require named C++ identifiers.");
	}
	Entry.Macro = std::move(Macro);
	if (Entry.bHook)
	{
		BindHook(Clang, Source, Member, Entry, Model.AllowsHeaderHookDefinitions());
		if (!Entry.bPre && !Entry.bOn && !Entry.bPost)
		{
			return;
		}
		const auto Prefix = "hook/" + Identity.Id + "/";
		Entry.Id = Prefix + MemberSlug(Entry.Name);
		Entry.Permission = Entry.Id;
		const auto Names = std::ranges::find(Entry.Macro.Fields, "CompatibleNames", &MetadataField::Name);
		if (Names != Entry.Macro.Fields.end())
		{
			for (const auto& OldName : Names->Value.Items)
			{
				Extension Alias = Entry;
				Alias.Name = OldName.Text;
				Alias.Id = Prefix + MemberSlug(Alias.Name);
				Alias.Permission = Alias.Id;
				Alias.DispatchId = Entry.Id;
				Alias.DefinitionUsr.clear();
				AddExtension(Model, std::move(Alias));
			}
		}
	}
	else
	{
		Entry.Id = Field(Entry.Macro, "ExportId");
		if (Entry.Id.empty())
		{
			Entry.Id = "event/" + Identity.Id + "/" + MemberSlug(Entry.Name);
		}
		Entry.Permission = Field(Entry.Macro, "Permission");
		BindEvent(Model, Clang, Source, Member, Entry);
		BindEventHostMember(Clang, Member, Entry);
	}
	AddExtension(Model, std::move(Entry));
}
} // namespace Mod::HeaderTool
