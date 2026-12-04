# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.ExportScan import declarations
from Source.Infrastructure.Python.TestContext import expect_equal


def main():
    count = 1000
    source = "".join(f"MOD_EXPORT_API() int Method{index}(int Input);\n" for index in range(count))
    exports = declarations(source)
    expect_equal(len(exports), count, "Recorded export declarations")
    expect_equal([entry["Line"] for entry in exports], list(range(1, count + 1)), "Every source location occurs once")
    for index, entry in enumerate(exports):
        expect_equal(entry["Macro"], "MOD_EXPORT_API", f"Export {index}")
        expect_equal(
            source[entry["Offset"] : entry["Offset"] + entry["Length"]].strip(),
            "MOD_EXPORT_API()",
            f"Exact source span of export {index}",
        )


if __name__ == "__main__":
    main()
