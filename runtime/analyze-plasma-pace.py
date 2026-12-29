#!/usr/bin/env python3
"""Analyze one staged Plasma pace run using the shared #66 classifier.

The analysis and classification live in runtime/plasma_pace_analysis.py so the
staged matrix and the nested Plasma lane apply identical criteria.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from plasma_pace_analysis import (  # noqa: E402
    AnalysisError,
    analyze_run,
    format_report,
    wait_for_bracket,
)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("run_dir")
    parser.add_argument("--json-out")
    parser.add_argument("--text-out")
    parser.add_argument("--wait-for-bracket", type=float, default=0, metavar="SECONDS")
    args = parser.parse_args()
    run_dir = Path(args.run_dir)
    try:
        if args.wait_for_bracket > 0:
            wait_for_bracket(run_dir, args.wait_for_bracket)
        result = analyze_run(run_dir)
        meta = result["meta"]
        report = format_report(
            meta,
            result["windows"],
            result["summary_by_speed"],
            result["pace_ratio_20x_over_4x"],
            result["criteria"],
            result["passed"],
        )
        passed = bool(result["passed"])
        rc = 0 if passed else 1
    except (AnalysisError, OSError, ValueError, KeyError, json.JSONDecodeError) as exc:
        message = f"FAIL analysis: {exc}\n"
        print(message, end="")
        result = {"error": str(exc), "passed": False}
        report = message
        rc = 1
    if args.json_out:
        Path(args.json_out).write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    if args.text_out:
        Path(args.text_out).write_text(report, encoding="utf-8")
    print(report, end="")
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
