# Copyright (c) 2026 Nelaric Contributors

add_library(ModHeaderToolCore STATIC
    Source/Analysis/Declarations/Ast/AnalysisArguments.cpp
    Source/Analysis/Declarations/Ast/AnalysisArguments.h
    Source/Analysis/Declarations/Ast/ClangLibrary.cpp
    Source/Analysis/Declarations/Ast/ClangLibrary.h
    Source/Analysis/Declarations/Ast/ClassExportSelection.cpp
    Source/Analysis/Declarations/Ast/ClassExportSelection.h
    Source/Analysis/Declarations/Ast/CursorSource.cpp
    Source/Analysis/Declarations/Ast/CursorSource.h
    Source/Analysis/Declarations/Ast/DeclarationAnalyzer.cpp
    Source/Analysis/Declarations/Ast/DeclarationAnalyzer.h
    Source/Analysis/Declarations/Ast/DeclarationBinding.cpp
    Source/Analysis/Declarations/Ast/DeclarationBinding.h
    Source/Analysis/Declarations/Ast/EngineHeader.h
    Source/Analysis/Declarations/Ast/ExtensionBinding.cpp
    Source/Analysis/Declarations/Ast/ExtensionBinding.h
    Source/Analysis/Declarations/Ast/FullView.h
    Source/Analysis/Declarations/Ast/FullViewSelection.cpp
    Source/Analysis/Declarations/Ast/FullViewSelection.h
    Source/Analysis/Declarations/Ast/Source.cpp
    Source/Analysis/Declarations/Ast/Source.h
    Source/Analysis/Declarations/Ast/SourceToolInvocation.cpp
    Source/Analysis/Declarations/Ast/SourceToolInvocation.h
    Source/Analysis/Declarations/Ast/Traversal.cpp
    Source/Analysis/Declarations/Ast/Traversal.h
    Source/Analysis/Declarations/Ast/TypeResolution.cpp
    Source/Analysis/Declarations/Ast/TypeResolution.h
    Source/App/Header/OptionsCheck.cpp
    Source/App/Header/OptionsCheck.h
    Source/App/Header/ScanCommand.cpp
    Source/App/Header/ScanCommand.h
    Source/Analysis/Declarations/Files/DiagnosticLocation.cpp
    Source/Analysis/Declarations/Files/DiagnosticLocation.h
    Source/Analysis/Declarations/Files/Path.cpp
    Source/Analysis/Declarations/Files/Path.h
    Source/Analysis/Declarations/Files/TextFile.cpp
    Source/Analysis/Declarations/Files/TextFile.h
    Source/Analysis/Declarations/Generation/Abi/NativeABIGenerator.cpp
    Source/Analysis/Declarations/Generation/Abi/NativeABIGenerator.h
    Source/Analysis/Declarations/Generation/Abi/NativeCode.cpp
    Source/Analysis/Declarations/Generation/Abi/NativeCode.h
    Source/Analysis/Declarations/Generation/Abi/NativeSignature.cpp
    Source/Analysis/Declarations/Generation/Abi/NativeSignature.h
    Source/Analysis/Declarations/Generation/APIExport.h
    Source/Analysis/Declarations/Generation/BlueprintExports.cpp
    Source/Analysis/Declarations/Generation/BlueprintExports.h
    Source/Analysis/Declarations/Generation/Artifacts/ArtifactEmitter.cpp
    Source/Analysis/Declarations/Generation/Artifacts/ArtifactEmitter.h
    Source/Analysis/Declarations/Generation/Artifacts/ArtifactRenderer.cpp
    Source/Analysis/Declarations/Generation/Artifacts/ArtifactRenderer.h
    Source/Analysis/Declarations/Generation/Artifacts/CppSignature.cpp
    Source/Analysis/Declarations/Generation/Artifacts/CppSignature.h
    Source/Analysis/Declarations/Generation/Artifacts/ExtensionWriter.cpp
    Source/Analysis/Declarations/Generation/Artifacts/ExtensionWriter.h
    Source/Analysis/Declarations/Generation/Artifacts/GeneratedBatch.h
    Source/Analysis/Declarations/Generation/Artifacts/GeneratedSource.cpp
    Source/Analysis/Declarations/Generation/Artifacts/GeneratedSource.h
    Source/Analysis/Declarations/Generation/Artifacts/GenerationDestination.cpp
    Source/Analysis/Declarations/Generation/Artifacts/GenerationDestination.h
    Source/Analysis/Declarations/Generation/Artifacts/GenerationManifest.cpp
    Source/Analysis/Declarations/Generation/Artifacts/GenerationManifest.h
    Source/Analysis/Declarations/Generation/Artifacts/GenerationOutput.cpp
    Source/Analysis/Declarations/Generation/Artifacts/GenerationOutput.h
    Source/Analysis/Declarations/Generation/Artifacts/GenerationPaths.cpp
    Source/Analysis/Declarations/Generation/Artifacts/GenerationPaths.h
    Source/Analysis/Declarations/Generation/Artifacts/HostBridgeWriter.cpp
    Source/Analysis/Declarations/Generation/Artifacts/HostBridgeWriter.h
    Source/Analysis/Declarations/Generation/Artifacts/LifecycleExport.cpp
    Source/Analysis/Declarations/Generation/Artifacts/LifecycleExport.h
    Source/Analysis/Declarations/Generation/Artifacts/OutputFiles.cpp
    Source/Analysis/Declarations/Generation/Artifacts/OutputFiles.h
    Source/Analysis/Declarations/Generation/Artifacts/OutputPaths.cpp
    Source/Analysis/Declarations/Generation/Artifacts/OutputPaths.h
    Source/Analysis/Declarations/Generation/Artifacts/ProjectionWriter.cpp
    Source/Analysis/Declarations/Generation/Artifacts/ProjectionWriter.h
    Source/Analysis/Declarations/Generation/Artifacts/SDKViewWriter.cpp
    Source/Analysis/Declarations/Generation/Artifacts/SDKViewWriter.h
    Source/Analysis/Declarations/Generation/Extension.cpp
    Source/Analysis/Declarations/Generation/Extension.h
    Source/Analysis/Declarations/Generation/ExportNameRules.cpp
    Source/Analysis/Declarations/Generation/ExportNameRules.h
    Source/Analysis/Declarations/Generation/ExportNames.cpp
    Source/Analysis/Declarations/Generation/ExportNames.h
    Source/Analysis/Declarations/Generation/ExportRedirects.cpp
    Source/Analysis/Declarations/Generation/ExportRedirects.h
    Source/Analysis/Declarations/Generation/GenerationCache.cpp
    Source/Analysis/Declarations/Generation/TargetGeneration.cpp
    Source/Analysis/Declarations/Generation/TargetGeneration.h
    Source/Analysis/Declarations/Generation/GenerationFields.cpp
    Source/Analysis/Declarations/Generation/GenerationFields.h
    Source/Analysis/Declarations/Generation/GenerationInput.h
    Source/Analysis/Declarations/Generation/GenerationInputReader.cpp
    Source/Analysis/Declarations/Generation/GenerationInputReader.h
    Source/Analysis/Declarations/Generation/GenerationModel.h
    Source/Analysis/Declarations/Generation/ModuleInput.cpp
    Source/Analysis/Declarations/Generation/ModuleInput.h
    Source/Analysis/Declarations/Generation/ResolvedType.h
    Source/Analysis/Declarations/Generation/TypeIdentity.h
    Source/Analysis/Declarations/Metadata/FunctionRedirect.h
    Source/Analysis/Declarations/Metadata/MetadataField.h
    Source/Analysis/Declarations/Metadata/MetadataName.cpp
    Source/Analysis/Declarations/Metadata/MetadataName.h
    Source/Analysis/Declarations/Metadata/MetadataOptions.h
    Source/Analysis/Declarations/Metadata/MetadataOptionsReader.cpp
    Source/Analysis/Declarations/Metadata/MetadataOptionsReader.h
    Source/Analysis/Declarations/Metadata/MetadataOptionsRefreshRequired.cpp
    Source/Analysis/Declarations/Metadata/MetadataOptionsRefreshRequired.h
    Source/Analysis/Declarations/Metadata/MetadataParser.h
    Source/Analysis/Declarations/Metadata/MetadataValidator.h
    Source/Analysis/Declarations/Metadata/MetadataValue.h
    Source/Analysis/Declarations/Metadata/Parser.cpp
    Source/Analysis/Declarations/Metadata/Parser.h
    Source/Analysis/Declarations/Metadata/RedirectFunctionName.h
    Source/Analysis/Declarations/Metadata/RedirectReader.cpp
    Source/Analysis/Declarations/Metadata/RedirectReader.h
    Source/Analysis/Declarations/Metadata/Validator.cpp
    Source/Analysis/Declarations/Metadata/Validator.h
    Source/Analysis/Declarations/Project/Project.h
    Source/Analysis/Declarations/Project/ProjectReader.cpp
    Source/Analysis/Declarations/Project/ProjectReader.h
    Source/Analysis/Declarations/Project/ProjectSources.cpp
    Source/Analysis/Declarations/Project/ProjectSources.h
    Source/Analysis/Declarations/Scan/ExportMacro.h
    Source/Analysis/Declarations/Scan/Lexer.cpp
    Source/Analysis/Declarations/Scan/Lexer.h
    Source/Analysis/Declarations/Scan/MacroNames.cpp
    Source/Analysis/Declarations/Scan/MacroNames.h
    Source/Analysis/Declarations/Scan/MacroScanner.cpp
    Source/Analysis/Declarations/Scan/MacroScanner.h
    Source/Analysis/Declarations/Scan/PendingMacro.h
    Source/Analysis/Declarations/Scan/ProjectScan.h
    Source/Analysis/Declarations/Scan/ProjectScanner.cpp
    Source/Analysis/Declarations/Scan/ProjectScanner.h
    Source/Analysis/Declarations/Scan/ScanReport.cpp
    Source/Analysis/Declarations/Scan/ScanReport.h
    Source/Analysis/Declarations/Scan/ScanResult.h
    Source/Analysis/Declarations/Scan/SourceCharacter.cpp
    Source/Analysis/Declarations/Scan/SourceCharacter.h
    Source/Analysis/Declarations/Scan/Token.h
)

target_include_directories(ModHeaderToolCore PRIVATE
    ../Source/Runtime/ExportMetadata/Public
)
target_include_directories(ModHeaderToolCore SYSTEM PRIVATE
    ThirdParty/nlohmann/include
    ThirdParty/clang/include
)
target_link_libraries(ModHeaderToolCore PUBLIC ModToolSupport
    PRIVATE ModSourceToolCore ModToolContracts ModToolExecution ${CMAKE_DL_LIBS})
if(WIN32)
    target_compile_definitions(ModHeaderToolCore PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

target_compile_features(ModHeaderToolCore PUBLIC cxx_std_20)
set_target_properties(ModHeaderToolCore PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)

if(MSVC)
    target_compile_options(ModHeaderToolCore PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModHeaderToolCore PRIVATE -Wall -Wextra -Wpedantic)
endif()
