#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Mutation check of the script tests: each mutation below changes one
decision in a script, and the script tests must then fail. Runs on a copy
of scripts/, app/cmake/ and tests/scripts/; the tree itself is not changed.

mutate_scripts.py [-k SUBSTRING]   exit 1 if a mutation is not killed
"""

import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))

# (script under the copy, test command, text, replacement)
MIC = ("scripts/mic_serial.py", ["python3", "tests/scripts/test_mic_serial.py"])
FW = ("app/cmake/fw_id.cmake", ["sh", "tests/scripts/test_fw_id.sh"])
MUTATIONS = [
    MIC + ('follow += f"req=#{tag} "', 'follow += ""'),
    MIC + ('find(got_line, f": req=#{tag} ")', 'find(got_line, ": ")'),
    MIC + ('got.endswith(f" {line}")', "True"),
    MIC + ('got != f"cmd: ok {line}"', 'not got.startswith("cmd: ok")'),
    MIC + ("return probe is None or not", "return probe is not None and not"),
    MIC + ('answer[0].startswith("cmd: error -22 ") and', 'answer[0].startswith("cmd: error") and'),
    MIC + ("if not answer or (follow is not None and not reason and len(answer) == 1):",
           "if not answer:"),
    MIC + ('.replace(f"req=#{tag} ", "")', ""),
    MIC + ('format(secrets.randbits(32), "08x")', 'format(secrets.randbits(32), "x")'),
    MIC + ("deadline[0] = time.monotonic() + REASON_TIMEOUT",
           "deadline[0] = time.monotonic() + ANSWER_TIMEOUT"),
    MIC + ("return send(s, text, None)", "return answer"),
    MIC + ("            if tries == 1:", "            if False:"),
    MIC + ("for attempt in range(tries):", "for attempt in range(3):"),
    MIC + ('if action == "cmd" and args[:1] == ["--once"]:', "if False:"),
    MIC + ("buf += s.read(max(1, s.in_waiting))", "buf += s.read(4096)"),
    FW + ("if(DEFINED tracked AND DEFINED sha", "if(DEFINED sha"),
    FW + ("tracked AND DEFINED sha AND DEFINED", "tracked AND DEFINED"),
    FW + ('string(SUBSTRING "${sha}" 0 12 id)', 'set(id "${sha}")'),
    FW + ("--untracked-files=no", "--untracked-files=all"),
    FW + ("--sort=-v:refname", "--sort=-refname"),
    FW + ("(0|[1-9][0-9]*)\\\\.(0|[1-9][0-9]*)\\\\.(0|[1-9][0-9]*)", "([0-9]+)\\\\.([0-9]+)\\\\.([0-9]+)"),
    FW + ('(-[0-9A-Za-z.-]+)?$")', '(-[0-9A-Za-z.-]+)?")'),
    FW + ('if(NOT DEFINED CMAKE_MATCH_4 OR "${CMAKE_MATCH_4}" STREQUAL "")', "if(TRUE)"),
    FW + ("            break()\n", ""),
    FW + ("          elseif(NOT DEFINED pre)", "          else()"),
    FW + ('if("${ver}" STREQUAL "dev" AND DEFINED pre)', "if(DEFINED pre)"),
    FW + ('      string(REPLACE "\\n" ";" tags "${tags}")\n', ""),
    FW + ("      string(APPEND id -dirty)\n", ""),
    # Writes the same text on every run.
    FW + ('file(CONFIGURE OUTPUT "${OUT}"\n  CONTENT "#define FW_ID \\"${id}\\"\\n#define FW_VER \\"${ver}\\"\\n" @ONLY)',
          'file(WRITE "${OUT}" "#define FW_ID \\"${id}\\"\\n#define FW_VER \\"${ver}\\"\\n")'),
]


def run(script, test, old, new):
    with tempfile.TemporaryDirectory() as tmp:
        for d in ("scripts", os.path.join("app", "cmake"), os.path.join("tests", "scripts")):
            shutil.copytree(os.path.join(ROOT, d), os.path.join(tmp, d))
        path = os.path.join(tmp, script)
        text = open(path).read()
        if text.count(old) != 1:
            return "not applicable"
        open(path, "w").write(text.replace(old, new))
        rc = subprocess.run(test, cwd=tmp, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL).returncode
        return "killed" if rc != 0 else "SURVIVED"


def main():
    only = sys.argv[2] if len(sys.argv) > 2 and sys.argv[1] == "-k" else None
    bad = 0
    for i, (script, test, old, new) in enumerate(MUTATIONS, 1):
        if only and only not in old:
            continue
        result = run(script, test, old, new)
        bad += result != "killed"
        print(f"{i:3} {result:14} {script}: {old.splitlines()[0]}")
    print(f"{len(MUTATIONS)} mutations, {bad} not killed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
