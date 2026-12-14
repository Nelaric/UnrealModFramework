# Copyright (c) 2026 Nelaric Contributors
"""Regression tests for the header documentation check and observation report."""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from check_header_docs import Header, changed_source_findings, xml_findings
from header_doc_ast import prepare_command
from header_doc_rules import is_project_header
from report_header_docs import build_report, main

HEADER = "UnrealPlugins/ModRuntime/Source/Test/Public/Lookup.h"
FILE_DOC = """/** @file Lookup.h
 * @brief Declares lookup interfaces for the test module.
 */
#pragma once
"""


class HeaderGateTests(unittest.TestCase):
    def test_new_header_requires_file_and_brief(self):
        source = "#pragma once\n"
        findings = changed_source_findings(Header(HEADER, None, "", source))
        self.assertEqual([item.rule for item in findings], ["DOC_FILE", "DOC_FILE_BRIEF"])
        self.assertEqual(changed_source_findings(Header(HEADER, None, "", FILE_DOC)), [])

    def test_legacy_findings_follow_unchanged_lines(self):
        before = "#pragma once\n//! Legacy comment.\nstruct Lookup;\n"
        self.assertEqual(changed_source_findings(Header(HEADER, HEADER, before, "\n" + before)), [])
        after = before.replace("Legacy comment.", "Updated comment.")
        self.assertEqual(
            [item.rule for item in changed_source_findings(Header(HEADER, HEADER, before, after))], ["DOC_FORMAT"]
        )

    def test_changed_comment_rechecks_empty_fields(self):
        before = FILE_DOC + "/** @brief Finds an item.\n * @param[in] Id\n */\nvoid Find(int Id);\n"
        after = before.replace(" * @param[in] Id\n", " * @param[in] Id\n * @note The lookup is local.\n")
        self.assertEqual(changed_source_findings(Header(HEADER, HEADER, before, before)), [])
        findings = changed_source_findings(Header(HEADER, HEADER, before, after))
        self.assertEqual([item.message for item in findings], ["Fill in @param Id"])

    def test_literal_markers_are_ignored(self):
        header = (
            FILE_DOC
            + """
constexpr const char* Example = R"cpp(//! Text in an example.
/** A block of example text. */
)cpp";
constexpr const char* Other = "///< Example";
"""
        )
        self.assertEqual(changed_source_findings(Header(HEADER, None, "", header)), [])

    def test_manual_templates_are_in_scope(self):
        self.assertTrue(is_project_header("UnrealPlugins/ModRuntime/Tools/SDK/Templates/Native.hpp"))
        self.assertTrue(is_project_header("UnrealPlugins/ModRuntime/Source/Test/Private/Lookup.hxx"))
        self.assertFalse(is_project_header("UnrealPlugins/ModRuntime/Tools/ThirdParty/clang/Index.h"))
        self.assertFalse(is_project_header("UnrealPlugins/ModRuntime/Source/Test/Public/Lookup.generated.h"))

    def test_xml_reports_fields_for_the_documented_signature(self):
        xml = f"""<doxygen>
  <compounddef kind="file">
    <sectiondef>
      <memberdef kind="function">
        <type>int</type><name>Find</name><argsstring>(int Key)</argsstring>
        <templateparamlist><param><type>typename Value</type></param></templateparamlist>
        <param><type>int</type><declname>Key</declname></param>
        <briefdescription><para>Finds a value.</para></briefdescription>
        <detaileddescription><para><parameterlist kind="param"><parameteritem>
          <parameternamelist><parametername>Id</parametername></parameternamelist>
          <parameterdescription><para>The lookup ID.</para></parameterdescription>
        </parameteritem></parameterlist></para></detaileddescription>
        <location file="{HEADER}" line="6" />
      </memberdef>
    </sectiondef>
  </compounddef>
</doxygen>
"""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "header.xml").write_text(xml, encoding="utf-8")
            outcomes = xml_findings(root, {HEADER: FILE_DOC + "/// Finds a value.\nint Find(int Key);\n"})
        self.assertEqual(len(outcomes), 1)
        _, findings = next(iter(outcomes.values()))
        self.assertCountEqual(
            [item.message for item in findings],
            [
                "Find(int Key): Missing @param Key",
                "Find(int Key): @param Id is absent from the declaration",
                "Find(int Key): Missing @tparam Value",
                "Find(int Key): Missing @return or @retval",
            ],
        )


def parsed(unit, skipped, declarations=()):
    return {
        "unit": unit,
        "status": "parsed",
        "headers": [{"file": HEADER.removeprefix("UnrealPlugins/ModRuntime/"), "skipped": skipped}],
        "declarations": declarations,
    }


def declaration(name, comment, line, *, returns=True):
    return {
        "file": HEADER.removeprefix("UnrealPlugins/ModRuntime/"),
        "name": name,
        "display": f"{name.rsplit('::', 1)[-1]}(int)",
        "usr": name,
        "line": line,
        "macro": False,
        "comment": comment,
        "parameters": ["Id"],
        "templateParameters": [],
        "returnsValue": returns,
    }


def scan(*units):
    return {
        "format": "UMF.HeaderDocScan",
        "schemaVersion": 1,
        "target": "TestEditor",
        "platform": "Win64",
        "architecture": "x64",
        "configuration": "Development",
        "units": units,
    }


class HeaderReportTests(unittest.TestCase):
    def test_python_scanner_reads_the_ubt_msvc_response_file(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            response = directory / "Compile Module.rsp"
            response.write_text(
                r'/I"Source Path" /DNAME=\"Value\" /std:c++20 /c /FoLookup.obj',
                encoding="utf-8",
            )
            command = {
                "directory": str(directory),
                "file": "Lookup.cpp",
                "command": 'cl.exe @"Compile Module.rsp" Lookup.cpp',
            }
            analysis = ["--target=x86_64-pc-windows-msvc"]
            working_directory, source, arguments = prepare_command(command, analysis)
        self.assertEqual(working_directory, directory)
        self.assertEqual(source, directory / "Lookup.cpp")
        self.assertEqual(
            arguments,
            [
                "clang",
                "-x",
                "c++",
                "-working-directory",
                str(directory),
                "-fms-extensions",
                "-fms-compatibility",
                "-fdelayed-template-parsing",
                "-I",
                "Source Path",
                "-D",
                'NAME="Value"',
                "-std=c++20",
                *analysis,
                str(source),
            ],
        )

    def test_partial_coverage_intersects_skipped_ranges_across_units(self):
        unseen = "UnrealPlugins/ModRuntime/Source/Test/Private/Hidden.h"
        evidence = scan(
            parsed("First.cpp", [[6, 10]]),
            parsed("Second.cpp", [[8, 12]]),
            {"unit": "Broken.cpp", "status": "parse-error"},
        )
        report = build_report(evidence, {HEADER: Path(HEADER), unseen: Path(unseen)})
        self.assertEqual(report["status"], "partial")
        self.assertEqual(report["headers"]["seen"], 1)
        self.assertEqual(report["headers"]["unseen"], [unseen])
        self.assertEqual(report["headers"]["skippedLines"], {HEADER: [[8, 10]]})
        self.assertEqual(report["translationUnits"][-1]["status"], "parse-error")

    def test_copydoc_counts_once_and_unresolved_returns_stay_visible(self):
        documented = declaration(
            "Test::Find",
            "/** @brief Finds a value.\n * @param Id The lookup ID.\n * @return The result.\n */",
            6,
        )
        inherited = declaration("Test::FindAgain", "/** @copydoc Test::Find(int) */", 8)
        unresolved = declaration("Test::Deferred", "/** @copydoc Test::Find(int) */", 10, returns=None)
        evidence = scan(
            parsed("First.cpp", [], [documented, inherited, unresolved]),
            parsed("Second.cpp", [], [documented]),
        )
        report = build_report(evidence, {HEADER: Path(HEADER)})
        self.assertEqual(report["status"], "partial")
        self.assertEqual(report["declarations"]["total"], 3)
        self.assertEqual(report["declarations"]["documented"], 2)
        self.assertEqual(report["declarations"]["unresolvedReturns"][0]["symbol"], "Test::Deferred")
        self.assertEqual(report["diagnostics"], [])

    def test_missing_generation_request_still_produces_an_artifact(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            output = root / "header-docs.json"
            argv = ["report_header_docs.py", str(root / "GenerationRequest.json"), ".", str(output)]
            with patch.object(sys, "argv", argv), contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(main(), 0)
            report = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(report["status"], "unavailable")
        self.assertIn("did not publish", report["reason"])


if __name__ == "__main__":
    unittest.main()
