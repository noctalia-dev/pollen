"""Exercise path routing and contribution checks without an Actions runner."""
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from affected import COMPONENTS, PACKAGE_NAMES, plan, selection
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
            ("greeter/src/main.cpp", "greeter"),
            ("calculator/src/window.cpp", "calculator"),
            ("luciole/src/app/application.cpp", "luciole"),
            ("pinentry/dialog.cpp", "pinentry"),
            ("portal/src/dbus/input_capture.cpp", "portal"),
            ("umbriel/tests/session_packaging.py", "umbriel"),
            ("session/pollen-session.in", "session"),
        ):
            with self.subTest(path=path):
                jobs = plan([path])
                self.assertEqual(suites(jobs), {component: component})
                self.assertFalse(jobs["website"] or jobs["packaging"])
                self.assertFalse(jobs["native"][0]["combined"])
                self.assertEqual(jobs["lint"], component != "session")

    def test_shared_code(self):
        for path in ("toolkit/ui/style.cpp", "meson.options", "third_party/wuffs/wuffs-v0.4.c",
                     "protocols/pollen-desktop-ipc/client.cpp", "protocols/wayland/example.xml"):
            self.assertEqual(suites(plan([path])).keys(), COMPONENTS, path)
        self.assertEqual(suites(plan(["protocols/umbriel-ipc/client.h"])).keys(),
                         {"desktop", "settings", "pinentry", "portal"})

    def test_umbriel_schema(self):
        jobs = plan(["umbriel/src/config/store.cpp"])
        self.assertEqual(suites(jobs), {"settings": "settings", "umbriel": "umbriel"})
        self.assertFalse(any(job["combined"] for job in jobs["native"]))

    def test_schema_integration(self):
        pair = plan(["desktop/app/application.cpp", "settings/src/main.cpp"])
        self.assertEqual([job["component"] for job in pair["native"] if job["combined"]], ["desktop"])
        jobs = plan(["settings/tests/desktop_live_test.cpp", "docs/bar.md"])
        self.assertTrue(jobs["website"])
        self.assertEqual(suites(jobs), {"desktop": "integration", "settings": "settings"})
        self.assertTrue(next(job for job in jobs["native"] if job["component"] == "desktop")["combined"])
        desktop = plan(["desktop/config/schema/config_sections.cpp"])["native"]
        self.assertEqual(desktop, [
            {"component": "desktop", "package": "pollen-desktop", "suite": "desktop", "combined": True},
        ])

    def test_docs_and_brand(self):
        self.assertFalse(plan(["CONTRIBUTING.md"])["native"])
        self.assertFalse(plan([".github/workflows/retest.yml"])["lint"])
        for path in ("website/package-lock.json", "docs/reference/windows.md"):
            jobs = plan([path])
            self.assertTrue(jobs["website"])
            self.assertFalse(jobs["native"] or jobs["lint"])
        actions = plan(["docs/reference/umbriel/actions.md"])
        self.assertTrue(actions["website"])
        self.assertEqual(suites(actions), {"umbriel": "umbriel"})
        brand = plan(["brand/logo/pollen-mark.svg"])
        self.assertTrue(brand["website"])
        self.assertEqual(suites(brand), {"settings": "settings", "greeter": "greeter", "luciole": "luciole"})

    @patch("affected.subprocess.run")
    @patch("affected.changed_files")
    def test_pushes_and_pull_requests_select_the_same_jobs(self, changed, git):
        git.return_value.returncode = 0
        events = {"push": "a" * 40, "pull_request": "HEAD^1"}
        for event, base in events.items():
            with self.subTest(event=event), patch.dict(os.environ, {
                "GITHUB_EVENT_NAME": event, "GITHUB_REF_TYPE": "branch", "BEFORE": events["push"],
            }):
                for path in ("desktop/app/application.cpp", "README.md", "settings/src/model/model.cpp"):
                    changed.return_value = [path]
                    self.assertEqual(selection(), (plan([path]), [path]))
                    changed.assert_called_with(base)

    def test_packages(self):
        for component, package in (("portal", "xdg-desktop-portal-umbriel"), ("umbriel", "umbriel")):
            with self.subTest(component=component):
                recipe = plan([f"packaging/nix/{package}.nix"])
                self.assertEqual(recipe["packages"], [package])
                self.assertFalse(recipe["native"])
                tag = plan([], tag=f"{component}/v1.2.3")
                self.assertEqual({job["package"] for job in tag["native"]}, {package, "pollen-toolkit"})
        self.assertEqual(plan(["packaging/nix/luciole.nix"])["packages"], ["luciole"])
        self.assertEqual(plan(["packaging/nix/pinentry-pollen.nix"])["packages"], ["pinentry-pollen"])
        self.assertEqual(plan(["pinentry/main.cpp"])["native"][0]["package"], "pinentry-pollen")
        self.assertEqual(plan(["packaging/nix/pollen-calc.nix"])["packages"], ["pollen-calc"])
        self.assertEqual(plan(["calculator/src/main.cpp"])["native"][0]["package"], "pollen-calc")
        package = plan(["packaging/nix/pollen-desktop.nix"])
        self.assertTrue(package["packaging"])
        self.assertEqual(package["packages"], ["pollen-desktop"])
        self.assertFalse(package["native"])
        for path in ("packaging/nix/pollen-toolkit.nix", "flake.lock"):
            self.assertEqual(set(plan([path])["packages"]), set(PACKAGE_NAMES.values()))

    def test_nix_helpers_only_evaluate_the_flake(self):
        for path in ("packaging/nix/devshell.nix", "packaging/nix/modules.nix"):
            jobs = plan([path])
            self.assertTrue(jobs["packaging"])
            self.assertEqual(jobs["packages"], [])
            self.assertEqual(jobs["native"], [])
        mixed = plan(["packaging/nix/devshell.nix", "desktop/app/application.cpp"])
        self.assertTrue(mixed["packaging"])
        self.assertEqual(mixed["packages"], [])
        self.assertEqual(suites(mixed), {"desktop": "desktop"})

    def test_release_scope(self):
        for component in COMPONENTS:
            jobs = plan([], tag=f"{component}/v1.2.3")
            expected = {"session"} if component == "session" else {component, "toolkit"}
            self.assertEqual(suites(jobs), {name: name for name in expected})
            self.assertEqual(set(jobs["packages"]), {PACKAGE_NAMES[name] for name in expected})
            self.assertEqual(jobs["lint"], component != "session")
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
            "desktop/main.cpp", "settings/main.cpp", "greeter/main.cpp", "toolkit/ui/button.cpp",
            "calculator/main.cpp", "luciole/main.cpp", "pinentry/main.cpp", "session/README.md", "session/meson.build",
            "portal/main.cpp", "umbriel/main.cpp", "protocols/ipc/client.cpp", "protocols/umbriel-ipc/client.cpp",
        }
        for component in COMPONENTS:
            with self.subTest(component=component):
                components, scoped = lint_scope(files, plan([], tag=f"{component}/v1.0.0"))
                if component == "session":
                    self.assertEqual(components, {"session"})
                    self.assertEqual(scoped, {"session/README.md", "session/meson.build"})
                    continue
                expected = {"toolkit/ui/button.cpp", "protocols/ipc/client.cpp"}
                if component != "toolkit":
                    expected.add(f"{component}/main.cpp")
                if component in {"desktop", "settings", "pinentry", "portal"}:
                    expected.add("protocols/umbriel-ipc/client.cpp")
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
