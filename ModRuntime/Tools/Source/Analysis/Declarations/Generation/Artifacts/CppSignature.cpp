// Copyright (c) 2026 Nelaric Contributors
#include "CppSignature.h"

#include "Analysis/Declarations/Generation/APIExport.h"
#include "Common/Hash/Hash.h"

#include <cstddef>
#include <string>

namespace Mod::HeaderTool
{
std::string CppSignature::ResultType(const APIExport& API)
{
	return "TModResult<" + API.Return.Public + ">";
}

std::string CppSignature::Parameters(const APIExport& API, bool bSource, bool bOriginalNames)
{
	std::string Result;
	for (std::size_t I = 0; I < API.Parameters.size(); ++I)
	{
		if (I)
		{
			Result += ", ";
		}
		Result +=
		    (bSource ? API.Parameters[I].Type.Cpp : API.Parameters[I].Type.Public) + " " +
		    (bOriginalNames && !API.Parameters[I].Name.empty() ? API.Parameters[I].Name : "Arg" + std::to_string(I));
	}
	return Result;
}

std::string CppSignature::Arguments(const APIExport& API, bool bSource)
{
	std::string Result;
	for (std::size_t I = 0; I < API.Parameters.size(); ++I)
	{
		if (I)
		{
			Result += ", ";
		}
		const auto Argument = "Arg" + std::to_string(I);
		Result += bSource ? "static_cast<" + API.Parameters[I].Type.Cpp + ">(" + Argument + ")" : Argument;
	}
	return Result;
}

std::string CppSignature::PointerType(const APIExport& API)
{
	std::string Result = API.Return.Cpp + " (" + API.DeclaringType + "::*)(";
	for (std::size_t I = 0; I < API.Parameters.size(); ++I)
	{
		if (I)
		{
			Result += ", ";
		}
		Result += API.Parameters[I].Type.Cpp;
	}
	return Result + ")" + (API.bConst ? " const" : "") + (API.bNoexcept ? " noexcept" : "");
}

namespace
{
std::string AccessorMember(const APIExport& API)
{
	return "Member_" + BuildTool::Hash::HashBytes(API.SourceSignature).substr(0, 16);
}
} // namespace

std::string CppSignature::AccessorName(const APIExport& API)
{
	return "FUMFPrivateAccess_" + BuildTool::Hash::HashBytes(API.DeclaringType).substr(0, 16);
}

std::string CppSignature::AccessorMethod(const APIExport& API)
{
	return " static constexpr auto " + AccessorMember(API) + "() noexcept { return static_cast<" + PointerType(API) +
	       ">(&" + API.DeclaringType + "::" + API.Name + "); }";
}

std::string CppSignature::MemberPointer(const APIExport& API)
{
	if (!API.PrivateAccess)
	{
		return "&" + API.DeclaringType + "::" + API.Name;
	}
	const auto End = API.DeclaringType.rfind("::");
	const auto Prefix = End == std::string::npos ? "::" : "::" + API.DeclaringType.substr(0, End + 2);
	return Prefix + AccessorName(API) + "::" + AccessorMember(API) + "()";
}
} // namespace Mod::HeaderTool
