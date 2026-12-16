"""Exercise the production ledger cadence and one-sample guard gate."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
source = (root / "src/NotchMon.cpp").read_text(encoding="utf-8-sig")


def function(name):
    match = re.search(r"static (?:DWORD|bool)\s+" + name + r"\([^;]*?\)\s*\{", source)
    assert match, name
    end = match.end()
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


code = r'''
#include <cstdio>
#include <cstdlib>
typedef unsigned long DWORD;
static int checks;
static void Check(bool ok, const char* label) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", label); std::exit(1); }
}
''' + "\n".join(function(name) for name in
               ("LedgerCadenceMs", "LedgerRefreshDue", "GuardLedgerNew")) + r'''
int main() {
    Check(LedgerCadenceMs(false) == 3000u, "paused ledger trigger is three seconds");
    Check(LedgerCadenceMs(true) == 2000u, "enabled ledger cadence stays two seconds");
    Check(LedgerRefreshDue(0, 10, true, false), "missing ledger retries immediately");
    Check(!LedgerRefreshDue(1000, 3999, true, false), "paused refresh waits until three seconds");
    Check(LedgerRefreshDue(1000, 4000, true, false), "paused refresh runs at three seconds");
    Check(!LedgerRefreshDue(1000, 2999, true, true), "enabled refresh waits until two seconds");
    Check(LedgerRefreshDue(1000, 3000, true, true), "enabled refresh runs at two seconds");
    Check(!LedgerRefreshDue(0, 100000, false, false), "in-flight refresh never overlaps");
    DWORD last = 1000;
    Check(!GuardLedgerNew(1000, 2000, &last) && last == 1000, "same ledger cannot count twice");
    Check(GuardLedgerNew(3000, 3000, &last) && last == 3000, "new ledger counts once");
    Check(!GuardLedgerNew(3000, 5000, &last), "new ledger duplicate is rejected");
    Check(!GuardLedgerNew(3000, 33000, &last) && last == 0, "stale ledger clears streak owner");
    Check(GuardLedgerNew(35000, 35000, &last), "fresh ledger restarts after stale gap");
    DWORD wrapLast = 0xfffffff0u;
    Check(GuardLedgerNew(0x00000010u, 0x00000010u, &wrapLast), "tick wrap accepts new ledger");
    Check(!GuardLedgerNew(0x00000010u, 0x00000020u, &wrapLast), "tick wrap still rejects duplicate");
    std::printf("PASS %d ledger cadence and fresh-sample checks\n", checks);
}
'''

with tempfile.TemporaryDirectory(prefix="notchmon-ledger-policy-") as directory:
    path = Path(directory)
    cpp, exe = path / "ledger.cpp", path / "ledger.exe"
    cpp.write_text(code, encoding="utf-8")
    subprocess.run(["E:/app/MinGW/bin/g++.exe", "-O2", "-Wall", "-Wextra",
                    "-finput-charset=UTF-8", str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=10)
