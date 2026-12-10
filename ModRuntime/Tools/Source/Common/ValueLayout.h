// Copyright (c) 2026 Nelaric Contributors
/** @file ValueLayout.h
 * @brief Parses the field layout used by extension payloads.
 * @details Part of ModTool's shared native utilities.
 */
#pragma once

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::Tools
{
/// A named scalar or nested struct field in extension wire order.
struct ValueField
{
	/** @brief Name by which this record is identified in ModTool's shared native
	 * utilities.
	 */
	std::string Name;
	/// Records the scalar selected for the value field.
	std::string_view Scalar;
	/// Collection of children tracked by the value field.
	std::vector<ValueField> Children;
};

/// Parses the field layout used by extension payloads.
class ValueLayout
{
public:
	/**
	 * @brief Parses a nested extension layout and rejects excess depth or fields.
	 * @pre The input text must outlive scalar views in the returned fields.
	 * @param Text Text supplied for the current operation.
	 * @return The parse selected for ModTool's shared native utilities.
	 */
	static std::vector<ValueField> Parse(std::string_view Text)
	{
		std::size_t Cursor = 0;
		unsigned Count = 0;
		auto Fields = ReadFields(Text, Cursor, 0, Count);
		if (Cursor != Text.size())
		{
			throw std::runtime_error("Trailing extension struct data.");
		}
		return Fields;
	}

private:
	/** @brief Reads the fields used by the value layout.
	 * @param Text Text supplied for the current operation.
	 * @param Cursor Cursor from the translation unit being examined.
	 * @param Depth Depth supplied for the current operation.
	 * @param Count Count supplied for the current operation.
	 * @return The fields selected for ModTool's shared native utilities.
	 */
	static std::vector<ValueField> ReadFields(std::string_view Text, std::size_t& Cursor, unsigned Depth,
	                                          unsigned& Count)
	{
		if (Depth >= 8 || Cursor >= Text.size() || Text[Cursor++] != '{')
		{
			throw std::runtime_error("Invalid extension struct boundary.");
		}
		std::vector<ValueField> Result;
		while (Cursor < Text.size() && Text[Cursor] != '}')
		{
			const auto Colon = Text.find(':', Cursor);
			const auto Name = Text.substr(Cursor, Colon - Cursor);
			constexpr std::string_view Letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
			constexpr std::string_view Identifier = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
			if (++Count > 128 || Colon == Text.npos || Name.empty() || Letters.find(Name.front()) == Letters.npos ||
			    Name.find_first_not_of(Identifier) != Name.npos ||
			    std::ranges::any_of(Result, [Name](const auto& Field) { return Field.Name == Name; }))
			{
				throw std::runtime_error("Invalid extension field name: " + std::string(Name));
			}
			ValueField Field{std::string(Name), {}, {}};
			Cursor = Colon + 1;
			if (Cursor < Text.size() && Text[Cursor] == '{')
			{
				Field.Children = ReadFields(Text, Cursor, Depth + 1, Count);
			}
			else
			{
				const auto End = Text.find(';', Cursor);
				Field.Scalar = Text.substr(Cursor, End - Cursor);
				if (End == Text.npos || (Field.Scalar != "FloatProperty" && Field.Scalar != "DoubleProperty" &&
				                         Field.Scalar != "IntProperty" && Field.Scalar != "Int64Property" &&
				                         Field.Scalar != "BoolProperty" && Field.Scalar != "ByteProperty"))
				{
					throw std::runtime_error("Invalid extension field type: " + Field.Name);
				}
				Cursor = End;
			}
			if (Cursor >= Text.size() || Text[Cursor++] != ';')
			{
				throw std::runtime_error("Invalid extension field separator.");
			}
			Result.push_back(std::move(Field));
		}
		if (Result.empty() || Cursor >= Text.size() || Text[Cursor++] != '}')
		{
			throw std::runtime_error("Invalid extension struct boundary.");
		}
		return Result;
	}
};
} // namespace Mod::Tools
