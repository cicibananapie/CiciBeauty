# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT
# See LICENSES/MIT.txt for the full license text.

"""Open a Visual Studio solution only when it is not already open."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys


# Use the IDE automation registry rather than process command lines: an IDE
# can switch solutions after startup, and several builds can share a basename.
INSPECT_SOLUTIONS = r'''
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false
Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;

public sealed class CiciVisualStudioSnapshot {
    public string[] solutions;
    public int[] uninspected;
}

public static class CiciVisualStudio {
    [DllImport("ole32.dll")]
    static extern int GetRunningObjectTable(int reserved, out IRunningObjectTable table);
    [DllImport("ole32.dll")]
    static extern int CreateBindCtx(int reserved, out IBindCtx context);

    static void Release(object value) {
        if (value != null && Marshal.IsComObject(value)) Marshal.ReleaseComObject(value);
    }

    public static CiciVisualStudioSnapshot Inspect() {
        IRunningObjectTable table = null;
        IBindCtx context = null;
        IEnumMoniker entries = null;
        var paths = new List<string>();
        var inspected = new HashSet<int>();
        var running = new List<int>();
        foreach (var process in Process.GetProcessesByName("devenv")) {
            using (process) { running.Add(process.Id); }
        }
        if (running.Count == 0) {
            return new CiciVisualStudioSnapshot {
                solutions = paths.ToArray(), uninspected = running.ToArray()
            };
        }
        try {
            Marshal.ThrowExceptionForHR(GetRunningObjectTable(0, out table));
            Marshal.ThrowExceptionForHR(CreateBindCtx(0, out context));
            table.EnumRunning(out entries);
            var item = new IMoniker[1];
            while (entries.Next(1, item, IntPtr.Zero) == 0) {
                object ide = null;
                object solution = null;
                try {
                    string name;
                    item[0].GetDisplayName(context, null, out name);
                    if (!name.StartsWith("!VisualStudio.DTE.", StringComparison.OrdinalIgnoreCase)) continue;
                    int pid;
                    if (!Int32.TryParse(name.Substring(name.LastIndexOf(':') + 1), out pid)) continue;
                    Marshal.ThrowExceptionForHR(table.GetObject(item[0], out ide));
                    solution = ide.GetType().InvokeMember("Solution", BindingFlags.GetProperty, null, ide, null);
                    var path = (string)solution.GetType().InvokeMember("FullName", BindingFlags.GetProperty, null, solution, null);
                    if (!String.IsNullOrEmpty(path)) paths.Add(path);
                    inspected.Add(pid);
                } catch (Exception) {
                    // Busy, starting, or inaccessible IDEs remain uninspected.
                } finally {
                    Release(solution);
                    Release(ide);
                    Release(item[0]);
                }
            }
        } finally {
            Release(entries);
            Release(context);
            Release(table);
        }
        return new CiciVisualStudioSnapshot {
            solutions = paths.ToArray(),
            uninspected = running.FindAll(pid => !inspected.Contains(pid)).ToArray()
        };
    }
}
"@
[CiciVisualStudio]::Inspect() | ConvertTo-Json -Compress
'''


def inspect_solutions() -> dict:
    powershell = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32/WindowsPowerShell/v1.0/powershell.exe"
    result = subprocess.run(
        [str(powershell), "-NoProfile", "-NonInteractive", "-Command", INSPECT_SOLUTIONS],
        check=True, capture_output=True, text=True, encoding="utf-8", timeout=15,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    state = json.loads(result.stdout)
    if (not isinstance(state, dict) or not isinstance(state.get("solutions"), list)
            or not all(isinstance(path, str) for path in state["solutions"])
            or not isinstance(state.get("uninspected"), list)):
        raise ValueError("Unexpected Visual Studio inspection result")
    return state


def open_solution(project: Path) -> bool:
    project = project.resolve()
    try:
        state = inspect_solutions()
        target = os.path.normcase(str(project))
        if any(os.path.normcase(str(Path(path).resolve())) == target for path in state["solutions"]):
            print(f"Visual Studio already has this solution open: {project}")
            return False
        if state["uninspected"]:
            print("Could not inspect every running Visual Studio instance; "
                  f"skipping automatic open to avoid a duplicate: {project}", file=sys.stderr)
            return False
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f"Could not inspect Visual Studio; skipping automatic open: {error}", file=sys.stderr)
        return False
    os.startfile(project)
    return True


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solution", type=Path)
    open_solution(parser.parse_args().solution)


if __name__ == "__main__":
    main()
