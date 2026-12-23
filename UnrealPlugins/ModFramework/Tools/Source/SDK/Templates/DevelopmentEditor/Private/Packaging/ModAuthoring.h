// Copyright (c) 2026 Nelaric Contributors
/** @file ModAuthoring.h
 * @brief Author SDK v1 adapters for an enabled executor. No game runtime
 * is linked into this module.
 */
#pragma once

#include "ModArchiveWriter.h"
#include "ModAuthorServices.h"
#include "ModPackageFormat.h"

namespace Mod::Editor
{
/// Per-build inputs. Keep adapter state only for the lifetime of this job.
struct FModAuthoringJob
{
	/// Installed SDK plugin root and private staging directory.
	const FString& SDK;
	const FString& Work;
	/// Absolute deadline shared with the cook.
	double Deadline;
	/// Published settings, including the language-neutral catalog.
	const FJsonObject& Settings;
	/// Shared service schema and dependency collection.
	FAuthorServices& Services;
	/// Add source digests with RecordPackageSource.
	TArray<TSharedPtr<FJsonValue>>& Inventory;
	/** @brief Registered executor. The common writer stamps this on classes and
	 * program files.
	 */
	FString ExecutorId;
	/// Absolute adapter resource path, determined by the SDK build.
	FString Resources;
	/** @brief Only this executor's declarations, with paths relative to its own
	 * namespace.
	 */
	TArray<TSharedPtr<FJsonValue>> Classes;
	/// Additional published permissions and extension requirements.
	TSharedRef<FJsonObject> Requirements = MakeShared<FJsonObject>();

	/** @brief Add a class without constructing package JSON or naming an
	 * executor.
	 * @param Callbacks Declared incoming operation bindings.
	 * @param Entry Backend entry or cooked class path.
	 * @param Id Unique identity of this implementation within the Mod.
	 * @param Parent Published SDK parent type ID.
	 * @param Scope Instance lifetime in the host session.
	 */
	void AddClass(const FString& Id, const FString& Parent, const FString& Scope, const FString& Entry,
	              TArray<TSharedPtr<FJsonValue>> Callbacks)
	{
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("classId"), Id);
		Item->SetStringField(TEXT("parentTypeId"), Parent);
		Item->SetStringField(TEXT("scope"), Scope);
		Item->SetStringField(TEXT("entry"), Entry);
		Item->SetArrayField(TEXT("callbacks"), MoveTemp(Callbacks));
		Classes.Add(MakeShared<FJsonValueObject>(Item));
	}
};

/** @brief Implement only the steps needed by the language. One adapter can
 * serve multiple source languages.
 */
class IModAuthoring
{
public:
	virtual ~IModAuthoring() = default;
	/** @brief Generate editor resources from the compiled SDK before distribution.
	 * @param Game Trusted public catalog for this SDK.
	 * @param Directory Empty output directory private to this adapter.
	 * @param Error Receives a diagnostic on failure.
	 * @return True if all resources were generated, or none are needed.
	 */
	virtual bool GenerateSDK(const Env::FGameCatalog& Game, const FString& Directory, FString& Error)
	{
		return true;
	}
	/** @brief Freeze sources, report public services and collect program-backed
	 * implementations.
	 * @param Error Receives a diagnostic on failure.
	 * @param Job Shared SDK inputs and declarations for this executor.
	 * @return True if the adapter accepted its sources.
	 */
	virtual bool Collect(FModAuthoringJob& Job, FString& Error)
	{
		return true;
	}
	/** @brief Discover script asset literals before migration.
	 * @param SDK Installed author SDK directory.
	 * @param Out Shared object and class reference collector.
	 * @param Error Receives the source location on failure.
	 * @details Use saved sources for the picker and frozen inputs after Collect.
	 * @return True if the adapter has no references or collected them all.
	 */
	virtual bool CollectAssetReferences(const FString& SDK, FAssetReferences& Out, FString& Error)
	{
		return true;
	}
	/** @brief Format a declaration for the Content Browser.
	 * @param Ref Selected object with its reflected type and load policy.
	 * @param Prefix UE prefix of the native class.
	 * @return Copyable expression or an empty string for unsupported adapters.
	 */
	virtual FString AssetExpression(const FAssetReference& Ref, const TCHAR* Prefix) const
	{
		return {};
	}
	/** @brief Optionally discover asset-backed implementations after migration.
	 * @param Error Receives a diagnostic on failure.
	 * @param Job Shared SDK inputs and declarations for this executor.
	 * @param Migrated Original package names and their cooked paths.
	 * @return True if the asset declarations were collected.
	 */
	virtual bool CollectAssets(FModAuthoringJob& Job, const TMap<FName, FString>& Migrated, FString& Error)
	{
		return true;
	}
	/** @brief Emit guest files only. Each file needs a logical path and its
	 * bytes.
	 * @param Error Receives a diagnostic on failure.
	 * @param Files Receives the emitted logical files and their bytes.
	 * @param Job Shared SDK inputs and declarations for this executor.
	 * @return True if compilation completed or no files were needed.
	 */
	virtual bool Compile(FModAuthoringJob& Job, TArray<FProgramOutput>& Files, FString& Error)
	{
		return true;
	}
};

/** @brief Fixed set of factories compiled from the game target's trusted
 * module registrations.
 */
class FModAuthoring
{
public:
	/** @brief Create all enabled adapters once for this packaging job.
	 * @param Inputs Shared SDK settings and staging paths for this build.
	 */
	explicit FModAuthoring(FModAuthoringJob Inputs) : Base(MoveTemp(Inputs))
	{
		Load();
	}
	/** @brief Visit enabled adapters without starting a packaging job.
	 * @param SDK Installed author plugin root.
	 * @param Visit Synchronous visitor with executor name and adapter.
	 * @return False if a visitor stopped discovery.
	 */
	static bool Preview(const FString& SDK, TFunctionRef<bool(const FString&, IModAuthoring&)> Visit);
	/** @brief Discover programs before deciding whether an asset-free package
	 * is permitted.
	 * @param Error Receives a diagnostic on failure.
	 * @param bHasPrograms Set when a program can be packaged without assets.
	 * @return True if all enabled adapters accepted the inputs.
	 */
	bool Collect(bool& bHasPrograms, FString& Error);
	/** @brief Gather references from each enabled language adapter.
	 * @param Out Receives declarations before package migration.
	 * @param Error Receives a declaration diagnostic.
	 * @return False if an adapter rejected a declaration.
	 */
	bool CollectAssetReferences(FAssetReferences& Out, FString& Error);
	/** @brief Run SDK generators in the build workspace without scanning Mod
	 * sources.
	 * @param Error Receives an adapter or catalog diagnostic.
	 * @return True only after all enabled adapters finish.
	 */
	bool GenerateSDK(FString& Error);
	/** @brief Validate and merge the independent declarations before starting
	 * any compiler.
	 * @param Classes Receives validated implementation records.
	 * @param Error Receives a diagnostic on failure.
	 * @param Extensions Merged dependencies and channel requirements.
	 * @param Migrated Original package names and their cooked paths.
	 * @return True if the complete implementation set is consistent.
	 */
	bool Bind(const TMap<FName, FString>& Migrated, TArray<TSharedPtr<FJsonValue>>& Classes,
	          TSharedPtr<FJsonObject>& Extensions, FString& Error);
	/** @brief Collect all files for one generic archive.
	 * @param Error Receives a diagnostic on failure.
	 * @param Files Receives the emitted logical files and their bytes.
	 * @return True when all selected adapters completed successfully.
	 */
	bool Compile(TArray<FProgramOutput>& Files, FString& Error);

private:
	struct FProvider
	{
		FModAuthoringJob Job;
		TUniquePtr<IModAuthoring> Tool;
	};
	FModAuthoringJob Base;
	TArray<FProvider> Providers;
	/// This definition is generated by MDT and never read from a Mod project.
	void Load();
	void Register(const TCHAR* Id, const TCHAR* Resources, TUniquePtr<IModAuthoring> Tool);
};
} // namespace Mod::Editor
