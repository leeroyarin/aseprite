"""Unified cross-platform runner for Smart Object Live Preview & Multi-Cel E2E Suites (Tiers 1-4).

Examples:
    python3 tests/run_smart_multicel_e2e.py
    python3 tests/run_smart_multicel_e2e.py --suite lua --tier 1
    python3 tests/run_smart_multicel_e2e.py --suite live_preview --filter T1_move
    python3 tests/run_smart_multicel_e2e.py --json-report /tmp/e2e_report.json
"""
import argparse
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

SUITES = {
    "lua": {
        "kind": "lua",
        "path": os.path.join(REPO, "tests", "smart_object", "test_multicel_e2e.lua"),
        "label": "Headless Lua Multi-Cel E2E",
    },
    "live_preview": {
        "kind": "ui",
        "path": os.path.join(REPO, "tests", "ui", "smart_live_preview_e2e_test.py"),
        "label": "UI Smart Live Preview E2E",
    },
    "multicel_ui": {
        "kind": "ui",
        "path": os.path.join(REPO, "tests", "ui", "multicel_edit_e2e_test.py"),
        "label": "UI Multi-Cel Edit E2E",
    },
}

RESULT_LINE_RE = re.compile(r"^\[(PASS|FAIL)\]\s+\[(?:Tier\s+(\d+)|([^\]]+))\]\s+([^:\n]+)(?::\s*(.*))?$")


def resolve_aseprite_exe(explicit=None):
    candidates = []
    if explicit:
        candidates.append(explicit)
    if os.environ.get("ASEPRITE_EXE"):
        candidates.append(os.environ["ASEPRITE_EXE"])
    if platform.system() == "Windows":
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite.exe"))
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite"))
    else:
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite"))
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite.exe"))
    for c in candidates:
        if c and os.path.isfile(c):
            return os.path.abspath(c)
    raise FileNotFoundError("Could not locate aseprite binary in: %r" % (candidates,))


def needs_xvfb():
    return platform.system() == "Linux" and not os.environ.get("DISPLAY")


def run_suite(key, spec, exe, args, user_dir):
    env = dict(os.environ)
    env["ASEPRITE_EXE"] = exe
    env["ASEPRITE_USER_FOLDER"] = user_dir
    if args.tier and args.tier != "all":
        env["ASEPRITE_E2E_TIER"] = args.tier
    else:
        env.pop("ASEPRITE_E2E_TIER", None)
    if args.filter:
        env["ASEPRITE_E2E_FILTER"] = args.filter
    else:
        env.pop("ASEPRITE_E2E_FILTER", None)

    if spec["kind"] == "lua":
        cmd = [exe, "-b", "--script", spec["path"]]
    else:
        cmd = [sys.executable, spec["path"], "--exe", exe, "--timeout", str(args.timeout)]
        if args.tier and args.tier != "all":
            cmd += ["--tier", args.tier]
        if args.filter:
            cmd += ["--filter", args.filter]
        if needs_xvfb():
            xvfb = shutil.which("xvfb-run")
            if not xvfb:
                raise RuntimeError("DISPLAY is unset on Linux and xvfb-run was not found on PATH")
            cmd = [xvfb, "-a"] + cmd

    t0 = time.time()
    proc_timeout = max(args.timeout * 4, 180)
    try:
        proc = subprocess.run(
            cmd,
            cwd=REPO,
            env=env,
            capture_output=True,
            text=True,
            timeout=proc_timeout,
        )
        rc = proc.returncode
        combined = proc.stdout + ("\n" + proc.stderr if proc.stderr else "")
    except subprocess.TimeoutExpired as exc:
        rc = -1
        out_s = (exc.stdout.decode("utf-8", "replace") if isinstance(exc.stdout, bytes) else (exc.stdout or ""))
        err_s = (exc.stderr.decode("utf-8", "replace") if isinstance(exc.stderr, bytes) else (exc.stderr or ""))
        combined = out_s + "\n" + err_s + f"\n[RUNNER TIMEOUT after {proc_timeout}s]"

    elapsed = time.time() - t0
    tests = []
    tier_counts = {str(t): {"passed": 0, "failed": 0} for t in range(1, 5)}

    for raw_line in combined.splitlines():
        line = raw_line.strip()
        m = RESULT_LINE_RE.match(line)
        if not m:
            continue
        status, tier_num, other_tag, name, detail = m.groups()
        tier_key = tier_num or other_tag or "unknown"
        ok = status == "PASS"
        tests.append({
            "suite": key,
            "tier": int(tier_num) if tier_num else tier_key,
            "name": name.strip(),
            "status": status,
            "detail": (detail or "").strip(),
        })
        if tier_key in tier_counts:
            tier_counts[tier_key]["passed" if ok else "failed"] += 1

    passed = sum(1 for t in tests if t["status"] == "PASS")
    failed = sum(1 for t in tests if t["status"] == "FAIL")

    # Flag process crashes / abnormal exits even if earlier tests failed
    crashed = (rc < 0) or (rc != 0 and "TOTAL:" not in combined)
    if (rc != 0 and failed == 0) or crashed:
        failed += 1
        tests.append({
            "suite": key,
            "tier": "Harness",
            "name": f"{key}_process_exit",
            "status": "FAIL",
            "detail": f"exit={rc}; tail={combined[-400:].strip()}",
        })
    elif passed + failed == 0:
        failed += 1
        tests.append({
            "suite": key,
            "tier": "Harness",
            "name": f"{key}_no_tests_matched",
            "status": "FAIL",
            "detail": f"0 tests matched (tier={args.tier}, filter={args.filter or '*'})",
        })

    return {
        "suite": key,
        "label": spec["label"],
        "returncode": rc,
        "elapsed_sec": round(elapsed, 2),
        "passed": passed,
        "failed": failed,
        "tier_counts": tier_counts,
        "tests": tests,
        "output": combined,
    }


def is_no_match_only(res):
    return (
        res["passed"] == 0
        and res["failed"] == 1
        and len(res["tests"]) == 1
        and res["tests"][0]["tier"] == "Harness"
        and res["tests"][0]["name"] in ("no_tests_matched", f"{res['suite']}_no_tests_matched")
        and res["returncode"] >= 0
    )


def main():
    parser = argparse.ArgumentParser(description="Run Smart Object Live Preview & Multi-Cel E2E suites.")
    parser.add_argument("--exe", default=None, help="Path to aseprite executable")
    parser.add_argument("--suite", default="all", choices=["all", "lua", "live_preview", "multicel_ui"])
    parser.add_argument("--tier", default="all", choices=["all", "1", "2", "3", "4"])
    parser.add_argument("--filter", default="", help="Substring filter on test names")
    parser.add_argument("--timeout", type=int, default=90, help="Per-operation UI test timeout (seconds)")
    parser.add_argument("--json-report", default=None, help="Optional path to write structured JSON report")
    parser.add_argument("--verbose", action="store_true", help="Print full stdout/stderr of every suite")
    args = parser.parse_args()

    exe = resolve_aseprite_exe(args.exe)
    selected_keys = list(SUITES.keys()) if args.suite == "all" else [args.suite]
    cross_suite_filter = (len(selected_keys) > 1) and bool(args.filter)

    user_dir = tempfile.mkdtemp(prefix="ase_e2e_user_")
    os.makedirs(os.path.join(user_dir, "extensions", "pixellab"), exist_ok=True)

    suite_results = []
    try:
        print(f"Executable : {exe}")
        print(f"Xvfb Auto  : {'yes' if needs_xvfb() else 'no'}")
        print(f"Suites     : {', '.join(selected_keys)} (tier={args.tier}, filter={args.filter or '*'})")
        print("=" * 76, flush=True)

        for key in selected_keys:
            spec = SUITES[key]
            print(f"\n>>> Running [{key}] {spec['label']} ...", flush=True)
            res = run_suite(key, spec, exe, args, user_dir)
            suite_results.append(res)
            if args.verbose:
                print(res["output"])
            elif cross_suite_filter and is_no_match_only(res):
                print(f"  [SKIP] [Harness] 0 tests matched in {key} (filter={args.filter})")
            else:
                for t in res["tests"]:
                    tier_lbl = f"Tier {t['tier']}" if isinstance(t["tier"], int) else str(t["tier"])
                    msg = f"  [{t['status']}] [{tier_lbl}] {t['name']}"
                    if t["status"] == "FAIL" and t["detail"]:
                        msg += f": {t['detail']}"
                    print(msg)
    finally:
        shutil.rmtree(user_dir, ignore_errors=True)

    # Under multi-suite --filter, treat 0-match sibling suites as skipped ONLY if at least
    # one test matched globally (preserving strict exit 1 when 0 tests match anywhere).
    if cross_suite_filter:
        real_pass = sum(r["passed"] for r in suite_results if not is_no_match_only(r))
        real_fail = sum(r["failed"] for r in suite_results if not is_no_match_only(r))
        if real_pass + real_fail > 0:
            for r in suite_results:
                if is_no_match_only(r):
                    r["skipped_no_match"] = True
                    r["failed"] = 0
                    r["tests"] = []
        else:
            print(
                f"\n  [FAIL] [Harness] no_tests_matched: 0 tests matched across all suites "
                f"(tier={args.tier}, filter={args.filter})"
            )

    # Summary Table
    print("\n" + "=" * 76)
    print(f"{'Suite':<16} {'Passed':>7} {'Failed':>7} {'T1':>6} {'T2':>6} {'T3':>6} {'T4':>6} {'Time(s)':>9}")
    print("-" * 76)
    total_pass, total_fail = 0, 0
    for r in suite_results:
        total_pass += r["passed"]
        total_fail += r["failed"]
        tc = r["tier_counts"]
        def fmt_tier(k):
            p, f = tc[k]["passed"], tc[k]["failed"]
            return f"{p}/{p + f}" if (p + f) else "-"
        print(
            f"{r['suite']:<16} {r['passed']:>7} {r['failed']:>7} "
            f"{fmt_tier('1'):>6} {fmt_tier('2'):>6} {fmt_tier('3'):>6} {fmt_tier('4'):>6} "
            f"{r['elapsed_sec']:>9.2f}"
        )
    print("-" * 76)
    print(f"{'TOTAL':<16} {total_pass:>7} {total_fail:>7}")
    print("=" * 76)

    all_ok = (
        (total_pass > 0)
        and (total_fail == 0)
        and all(r["returncode"] == 0 or r.get("skipped_no_match") for r in suite_results)
    )
    if args.json_report:
        report = {
            "executable": exe,
            "tier": args.tier,
            "filter": args.filter,
            "passed": total_pass,
            "failed": total_fail,
            "ok": all_ok,
            "suites": [
                {k: v for k, v in r.items() if k != "output"}
                for r in suite_results
            ],
        }
        os.makedirs(os.path.dirname(os.path.abspath(args.json_report)), exist_ok=True)
        with open(args.json_report, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=2)
        print(f"JSON report written to: {args.json_report}")

    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
