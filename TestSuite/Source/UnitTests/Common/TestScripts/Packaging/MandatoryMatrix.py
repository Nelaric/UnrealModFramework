# Copyright (c) 2026 Nelaric Contributors
import re

from Source.Infrastructure.Python.PackagingArchive import TARGETS
from Source.Infrastructure.Python.TestContext import TestContext, expect_equal

root = TestContext().root.parent
table = root / "ModRuntime/Source/Runtime/ModLoader/Private/ModPackageTargets.inl"
actual = re.findall(r"^MOD_TARGET\((\w+), (\w+), (\w+), (\w+)\)$", table.read_text(encoding="utf-8-sig"), re.M)
formats = {".dll": "Pe", ".so": "Elf", ".dylib": "MachO"}
expected = [(target.platform, target.architecture, target.cook, formats[target.library]) for target in TARGETS]
expect_equal(actual, expected, "Shared C++ target matrix used by the package writer and loader")
