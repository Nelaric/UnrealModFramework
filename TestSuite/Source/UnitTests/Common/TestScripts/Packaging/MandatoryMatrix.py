# Copyright (c) 2026 Nelaric Contributors
import re

from Source.Infrastructure.Python.TestContext import TestContext, expect_equal

root = TestContext().root.parent
public = root / "UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public"
table = (public / "ModPackageTargets.inl").read_text(encoding="utf-8-sig")
include = '#include "ModContentTargets.inl"'
expect_equal(table.count(include), 1, "The common cook table includes mobile targets once")
mobile = (public / "ModContentTargets.inl").read_text(encoding="utf-8-sig")
rows = table.replace(include, mobile).splitlines()
target = re.compile(r'\{TEXT\("(\w+)"\), TEXT\("(\w+)"\), TEXT\("(\w+)"\)\},')
actual = []
for row in rows:
    if not row.strip() or row.lstrip().startswith("//"):
        continue
    match = target.fullmatch(row.strip())
    if not match:
        raise ValueError(f"Invalid cook target declaration {row!r}")
    actual.append(match.groups())

expected = [
    ("Win64", "x64", "Windows"),
    ("Linux", "x64", "Linux"),
    ("Android", "arm64", "Android_ASTC"),
    ("IOS", "arm64", "IOS"),
    ("Mac", "x64", "Mac"),
    ("Mac", "arm64", "Mac"),
]
expect_equal(actual, expected, "Shared C++ cook targets used by the package writer and loader")
