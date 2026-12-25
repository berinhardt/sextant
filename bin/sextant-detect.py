#!/usr/bin/env python3
import json
import os
import re
import subprocess
import sys


class SextantError(Exception):
    pass


def run_git(root, args):
    return subprocess.run(
        ["git", *args],
        cwd=root,
        check=False,
        encoding="utf-8",
        capture_output=True,
    )


def discover_subprojects(root):
    subprojects = []
    for entry in os.scandir(root):
        if not entry.is_dir():
            continue
        tier1 = os.path.join(entry.path, "test", "tier1.sh")
        if os.path.isfile(tier1):
            subprojects.append(entry.name)
    return sorted(subprojects)


def compute_level(event, base_ref="", input_level=""):
    if event == "release":
        return 5
    if event == "workflow_dispatch":
        raw = "5" if input_level == "" else str(input_level)
        if not re.fullmatch(r"[1-5]", raw):
            raise SextantError(
                f"invalid workflow_dispatch level: {json.dumps(raw)}"
            )
        return int(raw)
    if event == "pull_request":
        if base_ref == "develop":
            return 3
        if base_ref == "master":
            return 4
        return 2
    raise SextantError(f"unsupported workflow event: {json.dumps(event)}")


def diff_files(root, base, head):
    if not base or not head or re.fullmatch(r"0+", base):
        return None
    for range_args in ([f"{base}...{head}"], [base, head]):
        result = run_git(
            root,
            ["-c", "core.quotepath=false", "diff", "--name-only", *range_args],
        )
        if result.returncode == 0:
            return [line for line in result.stdout.splitlines() if line]
    return None


def route_pull_request(root, subprojects, base_ref, base_sha, head_sha):
    head = head_sha
    if not head:
        result = run_git(root, ["rev-parse", "HEAD"])
        if result.returncode != 0:
            raise SextantError("git rev-parse HEAD failed")
        head = result.stdout.strip()

    changed = diff_files(root, base_sha, head)
    if changed is None and base_ref:
        ancestor = run_git(root, ["rev-parse", "--verify", f"origin/{base_ref}"])
        if ancestor.returncode == 0:
            changed = diff_files(root, ancestor.stdout.strip(), head)

    if changed is None or len(changed) == 0:
        return list(subprojects)

    selected = set()
    for changed_path in changed:
        slash = changed_path.find("/")
        if slash <= 0:
            print(
                f"sextant: {changed_path}: not under a subproject directory; "
                "selecting all subprojects",
                file=sys.stderr,
            )
            return list(subprojects)
        candidate = changed_path[:slash]
        if candidate == "lib":
            continue
        if candidate not in subprojects:
            print(
                f"sextant: {changed_path}: {candidate}/test/tier1.sh does not exist; "
                "selecting all subprojects",
                file=sys.stderr,
            )
            return list(subprojects)
        selected.add(candidate)

    return [subproject for subproject in subprojects if subproject in selected]


def detect():
    root = os.getcwd()
    event = os.environ.get("EVENT_NAME", "")
    base_ref = os.environ.get("PR_BASE_REF", "")
    base_sha = os.environ.get("PR_BASE_SHA", "")
    head_sha = os.environ.get("PR_HEAD_SHA", "")
    input_level = os.environ.get("INPUT_LEVEL", "")

    level = compute_level(event, base_ref, input_level)

    subprojects = discover_subprojects(root)
    if not subprojects:
        raise SextantError(
            "no subprojects discovered (expected ./<name>/test/tier1.sh)"
        )

    if event == "pull_request":
        selected = route_pull_request(
            root, subprojects, base_ref, base_sha, head_sha
        )
    else:
        selected = list(subprojects)

    matrix = json.dumps(selected, separators=(",", ":"))
    has_work = "true" if selected else "false"
    output_path = os.environ.get("GITHUB_OUTPUT", "")
    if not output_path:
        raise SextantError("GITHUB_OUTPUT is not set")

    with open(output_path, "a", encoding="utf-8") as output:
        output.write(f"matrix={matrix}\n")
        output.write(f"level={level}\n")
        output.write(f"has_work={has_work}\n")

    print(f"sextant: event={event} level={level} matrix={matrix}")


def main():
    try:
        detect()
    except SextantError as error:
        print(f"sextant: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
