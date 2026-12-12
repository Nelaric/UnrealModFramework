# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.PackagingArchive import TARGET_NAMES
from Source.Infrastructure.Python.PackagingArchiveCases import expect_archive_case

expect_archive_case(__file__, case="MissingTargets", missing=TARGET_NAMES)
