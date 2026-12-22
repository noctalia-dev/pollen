"""Exercise path routing and contribution checks without an Actions runner."""
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from affected import COMPONENTS, plan, selection
from authorship import invalid_commit, invalid_title
from lint import lint_scope, prose_errors, tidy_targets


def suites(jobs):
    return {entry["component"]: entry["suite"] for entry in jobs["native"]}


class ChangesTest(unittest.TestCase):
    def test_isolated_changes(self):
        for path, component in (
            ("desktop/shell/control_center/tabs/home_tab.cpp", "desktop"),
            ("third_party/luau/VM/src/lvmload.cpp", "desktop"),
            ("settings/src/ui/display_map.cpp", "settings"),
        ):
            with self.subTest(path=path):
                jobs = plan([path])
                self.assertEqual(suites(jobs), {component: component})
                self.assertFalse(jobs["website"] or jobs["packages"])
                self.assertFalse(jobs["native"][0]["combined"])

    def test_shared_code(self):
        for path in ("toolkit/ui/style.cpp", "meson.options", "third_party/wuffs/wuffs-v0.4.c",
                     "protocols/pollen-desktop-ipc/client.cpp", "protocols/wayland/example.xml"):
            self.assertEqual(suites(plan([path])).keys(), COMPONENTS, path)
        self.assertEqual(suites(plan(["protocols/umbriel-ipc/client.h"])).keys(), {"desktop", "settings"})

    def test_schema_integration(self):
        jobs = plan(["settings/tests/desktop_schema_test.cpp", "docs/bar.md"])
        self.assertTrue(jobs["website"])
        self.assertEqual(suites(jobs), {"desktop": "integration", "settings": "settings"})
        self.assertTrue(next(job for job in jobs["native"] if job["component"] == "desktop")["combined"])
        desktop = plan(["desktop/config/schema/config_sections.cpp"])["native"]
        self.assertEqual(desktop, [{"component": "desktop", "suite": "desktop", "combined": True}])

    def test_docs_and_brand(self):
        self.assertFalse(plan(["CONTRIBUTING.md"])["native"])
        self.assertFalse(plan([".github/workflows/retest.yml"])["lint"])
        for path in ("website/package-lock.json", "docs/reference/windows.md"):
            jobs = plan([path])
            self.assertTrue(jobs["website"])
            self.assertFalse(jobs["native"] or jobs["lint"])
        brand = plan(["brand/logo/pollen-mark.svg"])
        self.assertTrue(brand["website"])
        self.assertEqual(suites(brand), {"settings": "settings"})

    def test_main_builds_every_component_and_tests_changes(self):
        jobs = plan(["desktop/app/application.cpp"], main=True)
        self.assertEqual(suites(jobs), {"desktop": "desktop", "toolkit": "", "settings": ""})
        self.assertFalse(any(suites(plan(["README.md"], main=True)).values()))

    def test_packages(self):
        self.assertEqual(plan(["packaging/nix/pollen-desktop.nix"])["packages"], ["desktop"])
        for path in ("packaging/nix/pollen-toolkit.nix", "flake.lock"):
            self.assertEqual(set(plan([path])["packages"]), COMPONENTS)

    def test_release_scope(self):
        for component in COMPONENTS:
            jobs = plan([], tag=f"{component}/v1.2.3")
            expected = {component, "toolkit"}
            self.assertEqual(suites(jobs), {name: name for name in expected})
            self.assertEqual(set(jobs["packages"]), expected)
            self.assertTrue(jobs["lint"])
            self.assertFalse(jobs["website"] or any(job["combined"] for job in jobs["native"]))
        self.assertEqual(plan([], tag="v1.2.3-rc.1"), plan([], full=True))
        for tag in ("unknown/v1.2.3", "settings/vtest", "v"):
            with self.assertRaises(ValueError):
                plan([], tag=tag)

    def test_event_selection(self):
        with patch.dict(os.environ, {"GITHUB_EVENT_NAME": "push", "GITHUB_REF_TYPE": "branch", "BEFORE": "0"*40}):
            self.assertEqual(selection(), (plan([], full=True), None))
            os.environ.update(GITHUB_REF_TYPE="tag", GITHUB_REF_NAME="settings/v1.0.0")
            self.assertEqual(selection(), (plan([], tag="settings/v1.0.0"), None))


class QualityTest(unittest.TestCase):
    def test_component_tag_lint_scope(self):
        files = {
            "desktop/main.cpp", "settings/main.cpp", "toolkit/ui/button.cpp",
            "protocols/ipc/client.cpp", "protocols/umbriel-ipc/client.cpp",
        }
        for component in COMPONENTS:
            with self.subTest(component=component):
                components, scoped = lint_scope(files, plan([], tag=f"{component}/v1.0.0"))
                expected = {"toolkit/ui/button.cpp", "protocols/ipc/client.cpp"}
                if component != "toolkit":
                    expected.update({f"{component}/main.cpp", "protocols/umbriel-ipc/client.cpp"})
                self.assertEqual(components, {component, "toolkit"})
                self.assertEqual(scoped, expected)

    def test_credit_lines(self):
        self.assertTrue(invalid_commit("Copilot <bot@example.com>", "fix: typo"))
        self.assertTrue(invalid_commit("Ada", "fix: typo\n\nCo-authored-by: Claude <tool@example.com>"))
        self.assertFalse(invalid_commit("Ada", "fix: handle cursor movement\n\nCo-authored-by: Bob <bob@example.com>"))
        self.assertTrue(invalid_title("Generated with a tool"))
        self.assertFalse(invalid_title("fix(desktop): update the cursor"))

    def test_prose(self):
        self.assertEqual(list(prose_errors("Use `--help`.\n```sh\ngit diff -- file\n```\n")), [])
        self.assertEqual(len(list(prose_errors("A -- B \nA\u2014B"))), 4)

    def test_transitive_includes(self):
        with tempfile.TemporaryDirectory() as root:
            a, b, c, other = (str(Path(root) / name) for name in ("a.h", "b.h", "c.cpp", "d.cpp"))
            for path, include in ((a, "b.h"), (b, "lib/a.h"), (c, "b.h"), (other, "string")):
                Path(path).write_text(f'#include "{include}"\n')
            files = {a, b, c, other}
            self.assertEqual(tidy_targets(files, {a}), {c})
            self.assertEqual(tidy_targets(files, {other}), {other})
