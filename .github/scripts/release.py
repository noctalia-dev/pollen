"""Check Pollen's release keys and verify signed Git objects offline."""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from affected import release_scope

TABLE = ["Name", "Mail", "OpenPGP Key ID", "OpenPGP Key Fingerprint", "GitHub Username"]
KEYS = Path(".github/release_keys")
MAINTAINERS = Path("MAINTAINERS.md")
FINGERPRINT = re.compile(r"[0-9A-F]{40}(?:[0-9A-F]{24})?")
OBJECT_ID = re.compile(r"[0-9a-f]{40}(?:[0-9a-f]{24})?")
INVALID = {
    "BADSIG", "ERRSIG", "EXPSIG", "EXPKEYSIG", "REVKEYSIG", "KEYEXPIRED",
    "SIGEXPIRED", "KEYREVOKED", "NO_PUBKEY", "FAILURE", "NODATA",
}


def fingerprints(text):
    rows = []
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("|"):
            if not line.endswith("|"):
                raise ValueError("Incomplete maintainer table row")
            rows.append([cell.strip() for cell in line[1:-1].split("|")])
    if len(rows) < 3 or rows[0] != TABLE or len(rows[1]) != len(TABLE) or not all(
        re.fullmatch(r":?-+:?", cell) for cell in rows[1]
    ):
        raise ValueError("Expected one nonempty maintainer table in MAINTAINERS.md")

    approved = set()
    for row in rows[2:]:
        if len(row) != len(TABLE) or not all(row):
            raise ValueError("Each maintainer needs five nonempty fields")
        key_id, fingerprint = row[2:4]
        if not FINGERPRINT.fullmatch(fingerprint) or key_id != fingerprint[-16:]:
            raise ValueError("Expected a full uppercase fingerprint and matching key ID")
        if fingerprint in approved:
            raise ValueError(f"Duplicate fingerprint {fingerprint}")
        approved.add(fingerprint)
    return approved


def run(args, env):
    return subprocess.run(args, env=env, capture_output=True, check=True, timeout=30)


def load_keys(policy, env):
    table, keys = policy / MAINTAINERS, policy / KEYS
    if table.is_symlink() or keys.parent.is_symlink() or keys.is_symlink():
        raise ValueError("The signing policy must be stored in this repository")
    approved = fingerprints(table.read_text(encoding="utf-8"))
    if {path.name for path in keys.iterdir()} != {f"{key.lower()}.asc" for key in approved}:
        raise ValueError(f"Expected exactly one public key per maintainer fingerprint in {KEYS}")

    gpg = ["gpg", "--no-options", "--batch", "--no-autostart"]
    for key in sorted(approved):
        path = keys / f"{key.lower()}.asc"
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"Expected a regular file at {path}")
        blocks = re.findall(r"-----BEGIN PGP (.*?)-----", path.read_text(encoding="ascii"))
        if blocks != ["PUBLIC KEY BLOCK"]:
            raise ValueError(f"Expected one armored public key in {path}")
        info = run([*gpg, "--with-colons", "--show-keys", "--fingerprint", path], env)
        records = [line.split(b":") for line in info.stdout.splitlines()]
        # A signing subkey has its own fingerprint. Only a primary key can appear in the table.
        primary = [record[0] for record in records if record[0] in (b"pub", b"sec")]
        first = next((record[9] for record in records if record[0] == b"fpr" and len(record) > 9), None)
        if primary != [b"pub"] or first != key.encode():
            raise ValueError(f"Wrong primary fingerprint in {path}")
        run([*gpg, "--import-options", "import-minimal", "--import", path], env)
    return approved


def signer(status, approved):
    records = [line.removeprefix("[GNUPG:] ").split() for line in status.splitlines()
               if line.startswith("[GNUPG:] ")]
    codes = {record[0] for record in records if record}
    valid = [record for record in records if record and record[0] == "VALIDSIG"]
    if codes & INVALID or "GOODSIG" not in codes or len(valid) != 1 or len(valid[0]) != 11:
        raise ValueError("Expected one valid, unexpired, unrevoked OpenPGP signature")
    # VALIDSIG ends with the primary fingerprint even when a subkey signed the object.
    primary = valid[0][10]
    if primary not in approved:
        raise ValueError(f"Unapproved signing key {primary}")
    return primary


def verify(git, kind, oid, approved, env):
    gpg = shutil.which("gpg")
    try:
        result = run([*git, "-c", "gpg.format=openpgp", "-c", f"gpg.openpgp.program={gpg}",
                      f"verify-{kind}", "--raw", oid], env)
    except subprocess.CalledProcessError as error:
        raise ValueError(f"{kind} {oid} needs a valid signature from an approved maintainer") from error
    return signer(result.stderr.decode("utf-8", errors="replace"), approved)


def verify_tag(repo, tag, expected, approved, env):
    release_scope(tag)
    if not OBJECT_ID.fullmatch(expected):
        raise ValueError("Expected a full Git object ID for the triggering commit")
    git = ["git", "-C", repo]
    # Read and verify one immutable object, even if the ref moves during verification.
    oid = run([*git, "rev-parse", "--verify", f"refs/tags/{tag}"], env).stdout.decode().strip()
    if run([*git, "cat-file", "-t", oid], env).stdout != b"tag\n":
        raise ValueError("Release tags must be annotated and signed")
    header = run([*git, "cat-file", "tag", oid], env).stdout.split(b"\n\n", 1)[0].splitlines()
    if header[1:3] != [b"type commit", f"tag {tag}".encode()]:
        raise ValueError("The signed tag must name this release and directly target a commit")
    commit = run([*git, "rev-parse", "--verify", f"{oid}^{{commit}}"], env).stdout.decode().strip()
    if expected not in (commit, oid):
        raise ValueError("The tag no longer matches the triggering revision")
    version = run([*git, "show", f"{commit}:VERSION"], env).stdout.splitlines()
    if version != [tag.rpartition("/")[2].removeprefix("v").encode()]:
        raise ValueError("Release tag does not match the tagged commit's VERSION")
    primary = verify(git, "tag", oid, approved, env)
    print(f"Verified {tag} ({oid}) at {commit} with {primary}")


def verify_changes(repo, base, approved, env):
    if not OBJECT_ID.fullmatch(base):
        raise ValueError("Expected a full Git object ID for the previous policy")
    git = ["git", "-C", repo]
    run([*git, "merge-base", "--is-ancestor", base, "HEAD"], env)

    def policy_tree(revision):
        return run([*git, "ls-tree", revision, "--", MAINTAINERS, KEYS], env).stdout

    # A clean merge retains the signed policy. Git's path history can also skip a merge
    # restoring a pre-base tree (test_merge_cannot_silently_restore_an_older_policy).
    authorized = {policy_tree(base)}
    commits = run([*git, "rev-list", f"{base}..HEAD", "--", MAINTAINERS, KEYS], env)
    for oid in commits.stdout.decode().splitlines():
        primary = verify(git, "commit", oid, approved, env)
        authorized.add(policy_tree(oid))
        print(f"Verified policy update {oid} with {primary}")
    if policy_tree("HEAD") not in authorized:
        raise ValueError("The merged policy differs from the previous policy and all signed updates")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--policy", type=Path, default=Path("."))
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("check-policy")
    tag = commands.add_parser("verify-tag")
    tag.add_argument("tag")
    tag.add_argument("expected")
    changes = commands.add_parser("verify-changes")
    changes.add_argument("repository", type=Path)
    changes.add_argument("base")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="pollen-release-") as home:
        env = dict(os.environ, GNUPGHOME=home, GIT_CONFIG_GLOBAL=os.devnull,
                   GIT_CONFIG_NOSYSTEM="1", GIT_NO_REPLACE_OBJECTS="1")
        Path(home, "gpg.conf").write_text("no-auto-key-retrieve\nno-auto-key-import\nno-autostart\n")
        approved = load_keys(args.policy, env)
        if args.command == "check-policy":
            print(f"Validated {len(approved)} release keys")
        elif args.command == "verify-tag":
            verify_tag(Path.cwd(), args.tag, args.expected, approved, env)
        else:
            verify_changes(args.repository, args.base, approved, env)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(f"{error.cmd[0]} failed: {error.stderr.decode(errors='replace').strip() or error}")
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        sys.exit(f"Release verification failed: {error}")
