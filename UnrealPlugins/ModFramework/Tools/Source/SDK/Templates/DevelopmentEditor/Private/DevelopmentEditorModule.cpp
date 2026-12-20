// Copyright (c) 2026 Nelaric Contributors
/** @file DevelopmentEditorModule.cpp
 * @brief Register packaging and SDK-backed service authoring controls.
 */
#include "ModPackageEditor.h"
#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
#include "ModServiceNode.h"
#endif
#include "Modules/ModuleManager.h"

namespace Mod::Editor
{
/// Owns the toolbar and SDK service actions for the editor lifetime.
class FDevelopmentEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		PackageEditor = MakeUnique<FModPackageEditor>();
		PackageEditor->Startup();
#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
		if (!IsRunningCommandlet())
		{
			RegisterServiceEditor();
		}
#endif
	}

	void ShutdownModule() override
	{
#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
		UnregisterServiceEditor();
#endif
		PackageEditor.Reset();
	}

private:
	TUniquePtr<FModPackageEditor> PackageEditor;
};
} // namespace Mod::Editor

IMPLEMENT_MODULE(Mod::Editor::FDevelopmentEditorModule, DevelopmentEditor);
