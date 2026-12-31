"""Exercise the release checks in disposable repositories and keyrings."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import release


def table(key):
    return (
        "| Name | Mail | OpenPGP Key ID | OpenPGP Key Fingerprint | GitHub Username |\n"
        "| --- | --- | --- | --- | --- |\n"
        f"| Test | test@example.invalid | {key[-16:]} | {key} | test |\n"
    )


class PolicyTest(unittest.TestCase):
    def test_inconsistent_or_duplicate_keys(self):
        key = "1234" * 10
        text = table(key)
        for invalid in (text.replace(key, key[:32]), text.replace(key, "A" * 40),
                        text + text.splitlines()[-1], text + text, ""):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                release.fingerprints(invalid)

    def test_reject_expired_revoked_or_ambiguous_signature(self):
        key = "A" * 40
        status = f"[GNUPG:] GOODSIG test\n[GNUPG:] VALIDSIG subkey date time 0 4 0 22 8 00 {key}\n"
        for other in ("[GNUPG:] EXPKEYSIG test", "[GNUPG:] REVKEYSIG test", status):
            with self.subTest(other=other), self.assertRaises(ValueError):
                release.signer(status + other, {key})


@unittest.skipUnless(shutil.which("gpg") and shutil.which("gpgconf"), "GnuPG required for signing")
class ReleaseTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory(prefix="pollen-sign-")
        cls.addClassCleanup(temp.cleanup)
        cls.root = Path(temp.name)
        cls.env = dict(PATH=os.environ["PATH"], HOME=temp.name, GNUPGHOME=temp.name,
                       GIT_CONFIG_NOSYSTEM="1", LC_ALL="C")
        cls.addClassCleanup(subprocess.run, ["gpgconf", "--kill", "gpg-agent"], env=cls.env, check=True)
        gpg = ["gpg", "--batch", "--pinentry-mode", "loopback", "--passphrase", ""]
        cls.command(*gpg, "--quick-generate-key", "Release <test@example.invalid>", "ed25519", "cert", "1d")
        cls.key = cls.command("gpg", "--with-colons", "--list-keys").split("fpr:::::::::")[1].split(":")[0]
        cls.command(*gpg, "--quick-add-key", cls.key, "ed25519", "sign", "1d")
        cls.command(*gpg, "--quick-generate-key", "Other <other@example.invalid>", "ed25519", "sign", "1d")
        other = cls.command("gpg", "--with-colons", "--list-keys", "other@example.invalid")
        cls.other = other.split("fpr:::::::::")[1].split(":")[0]
        cls.other_key = cls.command("gpg", "--armor", "--export", cls.other)
        cls.policy = cls.root / "trusted"
        (cls.policy / release.KEYS).mkdir(parents=True)
        (cls.policy / release.MAINTAINERS).write_text(table(cls.key))
        (cls.policy / release.KEYS / f"{cls.key.lower()}.asc").write_text(
            cls.command("gpg", "--armor", "--export", cls.key)
        )

    @classmethod
    def command(cls, *args, cwd=None, success=True):
        result = subprocess.run(args, cwd=cwd or cls.root, env=cls.env, text=True, capture_output=True, timeout=30)
        if (result.returncode == 0) != success:
            raise AssertionError(f"{args} returned {result.returncode}\n{result.stdout}\n{result.stderr}")
        return result.stdout.strip()

    def setUp(self):
        self.repo = self.root / self._testMethodName
        shutil.copytree(self.policy, self.repo)
        self.git("init", "-b", "main")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        (self.repo / "VERSION").write_text("1.2.3\n")
        self.git("add", "VERSION", release.MAINTAINERS, release.KEYS)
        self.git("commit", "-m", "Initial policy")
        self.base = self.git("rev-parse", "HEAD")

    def git(self, *args):
        return self.command("git", *args, cwd=self.repo)

    def check(self, *args, success=True):
        return self.command(sys.executable, Path(release.__file__).resolve(), "--policy", self.policy, *args,
                            cwd=self.repo, success=success)

    def test_signed_project_and_component_tags(self):
        for tag in ("v1.2.3", "calculator/v1.2.3"):
            self.git("tag", "-u", self.key, "-m", "Release", tag)
            self.assertIn(self.key, self.check("verify-tag", tag, self.base))
        self.git("tag", "-u", self.key, "-m", "Version mismatch", "desktop/v1.2.4")
        self.check("verify-tag", "desktop/v1.2.4", self.base, success=False)
        self.git("update-ref", "refs/tags/desktop/v1.2.3", "v1.2.3")
        self.check("verify-tag", "desktop/v1.2.3", self.base, success=False)
        self.git("commit", "--allow-empty", "-m", "Different commit")
        self.check("verify-tag", "v1.2.3", self.git("rev-parse", "HEAD"), success=False)

    def test_existing_tag_uses_its_own_version_and_current_policy(self):
        self.git("tag", "-u", self.key, "-m", "Release", "v1.2.3")
        (self.repo / "VERSION").write_text("1.2.4\n")
        self.git("commit", "-am", "Bump version")
        self.check("verify-tag", "v1.2.3", self.base)
        path = self.repo / release.KEYS / f"{self.key.lower()}.asc"
        path.write_text(self.other_key)
        self.command(sys.executable, release.__file__, "check-policy", cwd=self.repo, success=False)
        path.rename(path.with_name(f"{self.other.lower()}.asc"))
        (self.repo / release.MAINTAINERS).write_text(table(self.other))
        self.command(sys.executable, release.__file__, "check-policy", cwd=self.repo)
        self.command(sys.executable, release.__file__, "verify-tag", "v1.2.3", self.base,
                     cwd=self.repo, success=False)

    def test_unsigned_or_untrusted_tags(self):
        self.git("tag", "v1.2.3")
        self.git("tag", "-a", "-m", "Unsigned", "settings/v1.2.3")
        self.git("tag", "-u", "other@example.invalid", "-m", "Unknown", "desktop/v1.2.3")
        for tag in ("v1.2.3", "settings/v1.2.3", "desktop/v1.2.3"):
            self.check("verify-tag", tag, self.base, success=False)

    def test_signed_update_survives_clean_merge(self):
        self.git("switch", "-c", "update")
        (self.repo / release.MAINTAINERS).write_text("Approved update\n" + table(self.key))
        self.git("commit", "-a", f"-S{self.key}", "-m", "Update")
        self.git("switch", "main")
        self.git("merge", "--no-ff", "-m", "Merge", "update")
        self.assertIn(self.key, self.check("verify-changes", self.repo, self.base))
        (self.repo / release.MAINTAINERS).write_text(table(self.key))
        self.git("commit", "-am", "Unsigned update")
        self.check("verify-changes", self.repo, self.base, success=False)

    def test_merge_cannot_silently_restore_an_older_policy(self):
        self.git("branch", "old-policy")
        (self.repo / release.MAINTAINERS).write_text("Approved update\n" + table(self.key))
        self.git("commit", "-a", f"-S{self.key}", "-m", "Update")
        base = self.git("rev-parse", "HEAD")
        self.git("switch", "old-policy")
        self.git("commit", "--allow-empty", "-m", "Unrelated change")
        self.git("merge", "-s", "ours", "-m", "Keep old policy", "main")
        self.check("verify-changes", self.repo, base, success=False)

    def test_new_signer_cannot_approve_own_addition(self):
        (self.repo / release.MAINTAINERS).write_text(table(self.key) + table(self.other).splitlines()[-1] + "\n")
        (self.repo / release.KEYS / f"{self.other.lower()}.asc").write_text(self.other_key)
        self.git("add", release.KEYS, release.MAINTAINERS)
        self.git("commit", f"-S{self.other}", "-m", "Self-approval")
        self.command(sys.executable, release.__file__, "check-policy", cwd=self.repo)
        self.check("verify-changes", self.repo, self.base, success=False)
