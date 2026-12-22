"""Verify the people credited on a pull request, including squash merge credits."""
import json
import os
import re
import sys

TOOL = re.compile(
    r"\b(claude|anthropic|copilot|cursor|chatgpt|openai|codex|gemini|aider|codeium|windsurf|devin-ai)\b|\[bot\]",
    re.I,
)
CREDIT = re.compile(r"^(co-authored-by|generated-by|assisted-by):\s*(.*)", re.I)


def invalid_title(title):
    return CREDIT.match(title.strip()) or re.match(r"^\W*generated (with|by)\b", title, re.I)


def invalid_commit(author, message):
    if TOOL.search(author):
        return True
    for line in message.splitlines():
        credit = CREDIT.match(line.strip())
        if credit and TOOL.search(credit[2]):
            return True
    return False


def main():
    failed = bool(invalid_title(os.environ["PR_TITLE"]))
    if failed:
        print("Remove the credit line from the pull request title.")
    count = 0
    for count, line in enumerate(sys.stdin, 1):
        commit = json.loads(line)
        author = commit["author"]
        if invalid_commit(f"{author['name']} <{author['email']}>", commit["message"]):
            print(f"{commit['sha'][:10]} credits a tool. Check its author and trailers.")
            failed = True
    if count != int(os.environ["COMMIT_COUNT"]):
        sys.exit("Could not verify every commit in this pull request.")
    if failed:
        sys.exit("Only credit people. See CONTRIBUTING.md under Contribution rules.")


if __name__ == "__main__":
    main()
