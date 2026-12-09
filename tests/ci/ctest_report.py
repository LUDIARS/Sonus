"""Run CTest and report actual outcomes, not the CTest headline percentage.

Requires Python 3.9+ and CTest with --output-junit support (3.21+).
Use --enforce-tool-core on native Windows, Tool Core ON / full Tool OFF.
"""
import argparse
import collections
import json
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
import test_profiles as profiles

PORTABLE_BUILDTOOL = {"buildtool_json_wav_edge_test", "buildtool_build_edge_test"}
TOOL_DISABLED = {"buildtool_indep_s7_defects_test", "tool_indep_s7_defects_test",
                 "tool_indep_s7_live_defects_test"}
# Named baseline prevents a missing test from being hidden by an unrelated addition.
RESTORED_TOOL = {"tool_" + name for name in """
model_test live_mixer_test live_profiler_test indep_sync_test core_host_test document_test
event_editor_test mixer_editor_test curve_editor_test spatial_preview_test runtime_compare_test
music_editor_test material_editor_test patch_editor_test decisions_test model_fix_test model_fix3_test
live_preview_test live_sync_test live_revert_test profiler_streams_test replay_test
live_concurrency_test live_v10_test
indep_s7_live_sync_test indep_s7_live_preview_test indep_s7_live_replay_test
indep_s7_live_threads_test indep_s7_live_revert_test indep_s7_live_recheck_test
indep_s7_live_Defect_ReconnectKeepsCellsTheToolPutBackWhileOffline
indep_s7_live_Defect_ResentBusyValueOvertakesANewerValue
indep_s7_live_Defect_ReserveStaysTakenAfterDocumentUndoOfALiveEffect
indep_s7_live_Defect_PhaseIsLiveAfterAFailedReload
indep_s7_live_Defect_ReloadWriterFailureIsNotAFailedPhase
indep_s7_live_Defect_BugReportRoundTripLosesNotesAndComparison
indep_s7_live_Defect_ConfigLineAcceptsNegativeAndOutOfRangeIntegers
indep_s7_live_Defect_TransitionAuditionNearABarLineDisagreesWithThePreview
indep_s7_live_Defect_TransitionAuditionAtTimeZeroSkipsTheFromState
indep_s7_live_Defect_ValueEditBuiltWithAStructuralEditIsLost
indep_s7_live_Defect_ReconnectSendsALiveStructuralEditAgain
indep_s7_live_Defect_PreviewLoadBuildAfterAHotReloadFails
indep_s7_live_Defect_TransitionPreviewUsesTheTargetsLeadInsteadOfTheBridges
indep_s7_live_Defect_RememberedAnswerGoesToAnotherGameWhenTheHelloArrivesAfterPoll
replay_cli indep_s7_live_cli_ok indep_s7_live_cli_mismatch indep_s7_live_cli_broken
indep_s7_live_cli_missing indep_s7_live_cli_replayfail
""".split()}
SYMLINK = "api_host_fs_symlink_test"


def is_tool(name):
    return name.startswith(("tool_", "buildtool_"))


def classify(case, disabled):
    status = case.get("status")
    if disabled:
        return "Disabled" if status == "disabled" else "Invalid"
    if status == "disabled":
        return "Invalid"
    if case.find("failure") is not None or case.find("error") is not None:
        return "Failed"
    skipped = case.find("skipped")
    if skipped is not None:
        reason = skipped.get("message", "")
        # Missing executable and failed fixture dependencies also appear as
        # <skipped> in CTest JUnit. They are NOT successful intentional skips.
        if status == "notrun" and (reason.startswith("SKIP_RETURN_CODE=") or
                                   reason.startswith("SKIP_REGULAR_EXPRESSION_MATCHED")):
            return "Skipped"
        return "NotRun"
    if status == "run":
        output = case.findtext("system-out", "")
        if re.search(r"\[==========\]\s+0 test\(s\) run", output):
            return "Invalid"
        return "Passed"
    return "Invalid"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--config")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--enforce-tool-core", action="store_true")
    parser.add_argument("--require-symlink", action="store_true")
    parser.add_argument("--domain", action="append", choices=profiles.DOMAINS,
                        help="repeat to combine domains; default all registered domains")
    parser.add_argument("--profile", choices=profiles.PROFILES, default="all")
    parser.add_argument("--configure-log", type=Path,
                        help="preserve the existing POSIX source exclusion report")
    parser.add_argument("--list", action="store_true", help="plan only; do not run CTest")
    parser.add_argument("--require-selected-pass", action="store_true",
                        help="require every selected non-disabled test, including dependencies, to pass")
    args = parser.parse_args()
    if args.enforce_tool_core and (args.domain or args.profile != "all"):
        parser.error("the complete Windows coverage gate requires --profile all and no domain filter")
    if args.enforce_tool_core and args.configure_log is None:
        parser.error("the complete Windows coverage gate requires --configure-log")
    if args.require_symlink and args.profile not in ("all", "symlink"):
        parser.error("--require-symlink needs the all or symlink profile")
    dest = args.output.resolve()
    dest.mkdir(parents=True, exist_ok=True)
    junit = dest / "ctest.xml"
    report = dest / "summary.json"
    for path in (junit, report, dest / "selection.json"):
        path.unlink(missing_ok=True)  # never accept a stale run
    cmd = ["ctest", "--test-dir", str(args.build.resolve())]
    if args.config:
        cmd.extend(["-C", args.config])
    inventory = subprocess.run(cmd + ["--show-only=json-v1"], check=True,
                               capture_output=True, text=True, encoding="utf-8")
    (dest / "inventory.json").write_text(inventory.stdout, encoding="utf-8")
    raw = json.loads(inventory.stdout)
    tests = raw["tests"]
    names = [test["name"] for test in tests]
    if not names or len(names) != len(set(names)):
        raise ValueError("empty or duplicate CTest inventory")
    disabled = {test["name"] for test in tests if any(
        p["name"] == "DISABLED" and str(p["value"]).upper() in ("TRUE", "ON", "1")
        for p in test.get("properties", []))}
    source = Path(__file__).resolve().parents[2]
    platform = profiles.native_platform(args.build.resolve())
    omissions = profiles.read_omissions(args.configure_log)
    chosen, selected, meta = profiles.select(tests, raw["backtraceGraph"], source,
                                              args.domain, args.profile, platform, omissions)
    plan = {"platform": platform, "profile": args.profile, "domains": args.domain or [],
            "configure_log_supplied": args.configure_log is not None,
            "posix_source_omissions": omissions,
            "tests": [{"name": n, **meta[n], "selection": "Requested" if n in chosen else
                       "Dependency" if n in selected else "NotSelected"} for n in names]}
    (dest / "selection.json").write_text(json.dumps(plan, indent=2), encoding="utf-8")
    print(f"{platform}/{args.profile}: {len(chosen)} requested, {len(selected - chosen)} dependencies, "
          f"{len(names) - len(selected)} not selected")
    if args.list:
        for row in plan["tests"]:
            if row["selection"] != "NotSelected":
                print(f'{row["selection"]}: {row["domain"]}/{row["capability"]}: {row["name"]}')
        return 0
    if args.profile == "device":
        import os
        if os.environ.get("SND_DEVICE_TEST") != "1":
            parser.error("device profile requires explicit SND_DEVICE_TEST=1")
    run_cmd = list(cmd)
    if selected != set(names):
        # CMake regex: escape punctuation, not spaces or ASCII letters. No shell.
        pattern = "^(" + "|".join(re.sub(r"([.\\^$*+?{}\[\]\\|()])", r"\\\1", n) for n in sorted(selected)) + ")$"
        if len(pattern) > 28000:
            raise ValueError("selection exceeds safe command length; select fewer domains")
        run_cmd.extend(["-R", pattern])
    selected_inventory = subprocess.run(run_cmd + ["--show-only=json-v1"], check=True,
                                        capture_output=True, text=True, encoding="utf-8")
    actual = {t["name"] for t in json.loads(selected_inventory.stdout)["tests"]}
    if actual != selected:
        raise ValueError(f"CTest selection differs from plan: extra={actual-selected}, missing={selected-actual}")
    run = subprocess.run(run_cmd + ["-j", str(args.jobs), "--output-on-failure",
                                   "--no-tests=error", "--output-junit", str(junit)])
    cases = list(ET.parse(junit).getroot().iter("testcase"))
    by_name = {case.get("name"): case for case in cases}
    errors = []
    if len(by_name) != len(cases) or set(by_name) != selected:
        errors.append("JUnit names differ from CTest inventory (or duplicate cases)")
    rows = []
    for name in names:
        if name not in selected:
            rows.append({"name": name, **meta[name], "status": "NotSelected", "reason": "outside requested profile/domain"})
            continue
        case = by_name.get(name)
        status = classify(case, name in disabled) if case is not None else "NotRun"
        reason = "missing from JUnit" if case is None else ""
        if case is not None:
            for tag in ("skipped", "failure", "error"):
                element = case.find(tag)
                if element is not None:
                    reason = element.get("message", "")
                    break
        if status == "Skipped" and case is not None:
            reason += " | " + case.findtext("system-out", "").strip()
        rows.append({"name": name, **meta[name], "status": status, "reason": reason})
    results = {row["name"]: row["status"] for row in rows}
    for row in rows:
        if row["status"] in ("Failed", "NotRun", "Invalid"):
            errors.append(f'{row["name"]}: {row["status"]}')
    if args.enforce_tool_core:
        if sys.platform != "win32":
            errors.append("--enforce-tool-core is for the Windows Tool Core baseline")
        tool = {name: status for name, status in results.items() if is_tool(name)}
        if len(tool) < 82 or sum(s == "Passed" for s in tool.values()) < 79:
            errors.append("Windows Tool Core baseline not met (82 registered / 79 passed)")
        for name, status in tool.items():
            if status == "Skipped":
                errors.append(f"unexpected tool skip: {name}")
            if status == "Disabled" and name not in TOOL_DISABLED:
                errors.append(f"unexpected tool disable: {name}")
        for name in RESTORED_TOOL | PORTABLE_BUILDTOOL:
            if tool.get(name) != "Passed":
                errors.append(f"restored test did not pass: {name}")
        for name in TOOL_DISABLED:
            if tool.get(name) != "Disabled":
                errors.append(f"aggregate test must stay disabled: {name}")
        for name in omissions:
            if is_tool(name):
                errors.append(f"tool source omitted at configure: {name}")
        if results.get("api_host_fs_test") != "Passed":
            errors.append("non-link root checks did not pass")
        if results.get(SYMLINK) not in ("Passed", "Skipped"):
            errors.append("symlink coverage status missing or failed")
        if results.get(SYMLINK) == "Skipped":
            row = next(row for row in rows if row["name"] == SYMLINK)
            if "Windows symlink privilege not held (1314)" not in row["reason"]:
                errors.append("symlink skipped for an unapproved reason")
    if args.require_selected_pass:
        for name in selected - disabled:
            if results.get(name) != "Passed":
                errors.append(f"selected test did not pass: {name}")
    if args.profile in ("device", "alsa", "locale"):
        for name in chosen - disabled:
            if results.get(name) != "Passed":
                errors.append(f"required capability did not pass: {name}")
    if args.require_symlink and results.get(SYMLINK) != "Passed":
        errors.append("symlink-capable lane must actually pass link assertions")
    if run.returncode:
        errors.append(f"CTest exit code {run.returncode}")
    summary = {}
    scopes = [("all", rows), ("tool", [r for r in rows if is_tool(r["name"])])]
    scopes += [(d, [r for r in rows if r["domain"] == d]) for d in profiles.DOMAINS]
    for scope, subset in scopes:
        if not subset:
            continue
        counts = collections.Counter(row["status"] for row in subset)
        summary[scope] = {"Registered": len(subset), **{s: counts[s] for s in
                          ("Passed", "Skipped", "Disabled", "Failed", "NotRun", "Invalid", "NotSelected")}}
    report.write_text(json.dumps({"summary": summary, "tests": rows, "errors": errors,
                                  "ctest_exit": run.returncode, "platform": platform, "profile": args.profile,
                                  "posix_source_omissions": omissions}, indent=2, ensure_ascii=False),
                      encoding="utf-8")
    print("| Scope | Registered | Passed | Skipped | Disabled | Failed | NotRun | Invalid | NotSelected |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for scope, counts in summary.items():
        print("| " + scope + " | " + " | ".join(map(str, counts.values())) + " |")
    for row in rows:
        if row["status"] not in ("Passed", "NotSelected"):
            print(f'{row["status"]}: {row["name"]}: {row["reason"]}')
    for error in errors:
        print(f"ERROR: {error}", file=sys.stderr)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
