// Copyright (c) 2026 Nelaric Contributors
#include "CompilerDialect.h"

#include <algorithm>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace Mod::Platform
{
bool RequiresShortSourcePath(const std::filesystem::path& Source, std::string_view Format)
{
#ifdef _WIN32
	return Format == "msvc" && Source.native().size() >= MAX_PATH;
#else
	(void)Source;
	(void)Format;
	return false;
#endif
}

bool HasSharedCompilerOutputs(const std::vector<std::string>& Arguments, std::string_view Format)
{
	return std::ranges::any_of(Arguments,
	                           [Format](std::string_view Argument)
	                           {
		                           if (Argument.starts_with('@'))
		                           {
			                           return true;
		                           }
		                           if (Format == "msvc")
		                           {
			                           if (Argument.starts_with('/') || Argument.starts_with('-'))
			                           {
				                           Argument.remove_prefix(1);
			                           }
			                           return Argument == "Zi" || Argument == "ZI" || Argument == "ANALYZE" ||
			                                  Argument.starts_with("analyze") || Argument.starts_with("Fd") ||
			                                  Argument.starts_with("Fa") || Argument.starts_with("Fi") ||
			                                  Argument.starts_with("Fp") || Argument.starts_with("Yc") ||
			                                  Argument.starts_with("FR");
		                           }
		                           return Argument.starts_with("-save-temps") || Argument.starts_with("-dumpbase") ||
		                                  Argument.starts_with("-fmodules-cache-path") ||
		                                  Argument.starts_with("-fprofile-note");
	                           });
}
} // namespace Mod::Platform
