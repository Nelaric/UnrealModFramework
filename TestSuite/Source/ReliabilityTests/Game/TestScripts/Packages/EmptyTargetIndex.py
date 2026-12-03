# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.PackagingArchiveCases import expect_archive_case, TARGET_NAMES

expect_archive_case(__file__, case="MissingTargets", missing=TARGET_NAMES)
