// Copyright (c) 2026 Nelaric Contributors
/** @file HostShaderCatalog.cpp
 * @brief Captures ShaderType, pipeline, vertex factory and parameter
 * registrations without invoking a shader compiler.
 */
#include "HostContentExporter.h"

#include "Containers/List.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Shader.h"
#include "ShaderParameterMetadata.h"
#include "VertexFactory.h"

namespace Mod::ExportCodeGenerator::HostContent
{
namespace
{
template <typename T> TArray<const T*> RegisteredTypes()
{
	TArray<const T*> Types;
	for (typename TLinkedList<T*>::TIterator It(T::GetTypeList()); It; It.Next())
	{
		Types.Add(*It);
	}
	Types.Sort([](const T& A, const T& B) { return FCString::Strcmp(A.GetName(), B.GetName()) < 0; });
	return Types;
}

/** @brief Assigns snapshot-local symbols to shader parameter layouts.
 * Different shaders can all declare FParameters. First use in sorted
 * shader order identifies layouts independently of process addresses.
 */
class FHostShaderBindings
{
public:
	FString Reference(const FShaderParametersMetadata* Metadata)
	{
		if (const FString* Symbol = Symbols.Find(Metadata))
		{
			return *Symbol;
		}
		const FString Symbol = FString::FromInt(Pending.Add(Metadata));
		Symbols.Add(Metadata, Symbol);
		return Symbol;
	}

	void AddUniforms(FJsonObject& Type, const TSet<const FShaderParametersMetadata*>& Uniforms)
	{
		auto Sorted = Uniforms.Array();
		Sorted.Sort([](const FShaderParametersMetadata& A, const FShaderParametersMetadata& B)
		            { return FCString::Strcmp(A.GetStructTypeName(), B.GetStructTypeName()) < 0; });
		TArray<TSharedPtr<FJsonValue>> Names;
		for (const auto* Uniform : Sorted)
		{
			Names.Add(MakeShared<FJsonValueString>(Reference(Uniform)));
		}
		Type.SetArrayField(TEXT("uniforms"), MoveTemp(Names));
	}

	TSharedRef<FJsonObject> Describe()
	{
		const auto Result = MakeShared<FJsonObject>();
		// Nested structures can be shared. Visit each registration
		// once, including new entries discovered during traversal.
		for (int32 Index = 0; Index < Pending.Num(); ++Index)
		{
			const auto& Layout = *Pending[Index];
			const auto Structure = MakeShared<FJsonObject>();
			Structure->SetStringField(TEXT("type"), Layout.GetStructTypeName());
			Structure->SetNumberField(TEXT("size"), Layout.GetSize());
			Structure->SetNumberField(TEXT("bindingFlags"), static_cast<uint32>(Layout.GetBindingFlags()));
			if (const TCHAR* Name = Layout.GetShaderVariableName())
			{
				Structure->SetStringField(TEXT("variable"), Name);
			}
			if (Layout.HasStaticSlot())
			{
				Structure->SetStringField(TEXT("staticSlot"), Layout.GetStaticSlotName());
			}
			if (Layout.IsLayoutInitialized())
			{
				Structure->SetStringField(TEXT("layoutSignature"), LexToString(Layout.GetLayoutSignature()));
			}
			TArray<TSharedPtr<FJsonValue>> Members;
			for (const auto& Field : Layout.GetMembers())
			{
				Members.Add(MakeShared<FJsonValueObject>(DescribeMember(Field)));
			}
			Structure->SetArrayField(TEXT("members"), MoveTemp(Members));
			Result->SetObjectField(FString::FromInt(Index), Structure);
		}
		return Result;
	}

private:
	TSharedRef<FJsonObject> DescribeMember(const FShaderParametersMetadata::FMember& Field)
	{
		const auto Member = MakeShared<FJsonObject>();
		Member->SetStringField(TEXT("name"), Field.GetName());
		Member->SetStringField(TEXT("shaderType"), Field.GetShaderType());
		Member->SetNumberField(TEXT("baseType"), static_cast<uint32>(Field.GetBaseType()));
		Member->SetNumberField(TEXT("precision"), Field.GetPrecision());
		Member->SetNumberField(TEXT("rows"), Field.GetNumRows());
		Member->SetNumberField(TEXT("columns"), Field.GetNumColumns());
		Member->SetNumberField(TEXT("elements"), Field.GetNumElements());
		Member->SetNumberField(TEXT("offset"), Field.GetOffset());
		if (const auto* Nested = Field.GetStructMetadata())
		{
			Member->SetStringField(TEXT("struct"), Reference(Nested));
		}
		return Member;
	}

	TArray<const FShaderParametersMetadata*> Pending;
	TMap<const FShaderParametersMetadata*, FString> Symbols;
};
} // namespace

void CollectShaders(FJsonObject& Contract)
{
	FHostShaderBindings Bindings;
	const auto Types = MakeShared<FJsonObject>();
	for (const auto* Type : RegisteredTypes<FShaderType>())
	{
		const auto Item = MakeShared<FJsonObject>();
		Item->SetNumberField(TEXT("category"), static_cast<uint32>(Type->GetTypeForDynamicCast()));
		Item->SetNumberField(TEXT("frequency"), static_cast<uint32>(Type->GetFrequency()));
		Item->SetNumberField(TEXT("permutations"), Type->GetPermutationCount());
		Item->SetStringField(TEXT("source"), Type->GetShaderFilename());
		Item->SetStringField(TEXT("entry"), Type->GetFunctionName());
		if (const auto* Root = Type->GetRootParametersMetadata())
		{
			Item->SetStringField(TEXT("parameters"), Bindings.Reference(Root));
		}
		Bindings.AddUniforms(*Item, Type->GetReferencedUniformBuffers());
		Types->SetObjectField(Type->GetName(), Item);
	}
	const auto Pipelines = MakeShared<FJsonObject>();
	for (const auto* Pipeline : RegisteredTypes<FShaderPipelineType>())
	{
		TArray<TSharedPtr<FJsonValue>> Names;
		for (const auto* Stage : Pipeline->GetStages())
		{
			Names.Add(MakeShared<FJsonValueString>(Stage->GetName()));
		}
		Pipelines->SetArrayField(Pipeline->GetName(), MoveTemp(Names));
	}
	const auto Factories = MakeShared<FJsonObject>();
	for (const auto* Factory : RegisteredTypes<FVertexFactoryType>())
	{
		const auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("source"), Factory->GetShaderFilename());
		Item->SetNumberField(TEXT("flags"), static_cast<uint32>(Factory->GetFlags()));
		Bindings.AddUniforms(*Item, Factory->GetReferencedUniformBuffers());
		Factories->SetObjectField(Factory->GetName(), Item);
	}
	Contract.SetObjectField(TEXT("shaderTypeCatalog"), Types);
	Contract.SetObjectField(TEXT("shaderPipelineCatalog"), Pipelines);
	Contract.SetObjectField(TEXT("vertexFactoryCatalog"), Factories);
	Contract.SetObjectField(TEXT("shaderBindingSchemas"), Bindings.Describe());
}
} // namespace Mod::ExportCodeGenerator::HostContent
