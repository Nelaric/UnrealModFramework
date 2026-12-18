// Copyright (c) 2026 Nelaric Contributors
#include "ModPackageEditor.h"
#include "ModServiceNode.h"
#include "Modules/ModuleManager.h"

namespace Mod::Editor
{
class FDevelopmentEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		PackageEditor = MakeUnique<FModPackageEditor>();
		PackageEditor->Startup();
		if (!IsRunningCommandlet())
		{
			RegisterServiceEditor();
		}
	}

	void ShutdownModule() override
	{
		UnregisterServiceEditor();
		PackageEditor.Reset();
	}

private:
	TUniquePtr<FModPackageEditor> PackageEditor;
};
} // namespace Mod::Editor

IMPLEMENT_MODULE(Mod::Editor::FDevelopmentEditorModule, DevelopmentEditor);
