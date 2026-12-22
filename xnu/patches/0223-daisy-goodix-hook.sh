#!/usr/bin/env bash
set -euo pipefail
TARGET="${1:-bsd/dev/vince_input.c}"
[ -f "$TARGET" ] || exit 0

python3 - "$TARGET" <<'PY'
import re, sys
from pathlib import Path

p = Path(sys.argv[1])
src = p.read_text()

old_th = (
    "\tthread_t th = THREAD_NULL;\n"
    "\tif (di_tlmm && kernel_thread_start(daisy_keys_thread, NULL, &th) == KERN_SUCCESS) {\n"
    "\t\tthread_deallocate(th);\n"
    "\t}\n"
    "\tif (di_tlmm && di_gcc && di_qup &&\n"
    "\t    kernel_thread_start(daisy_touch_thread, NULL, &th) == KERN_SUCCESS) {\n"
    "\t\tthread_deallocate(th);\n"
    "\t}"
)
new_th = (
    "\tthread_t th_keys = THREAD_NULL;\n"
    "\tthread_t th_touch = THREAD_NULL;\n"
    "\tif (di_tlmm && kernel_thread_start(daisy_keys_thread, NULL, &th_keys) == KERN_SUCCESS) {\n"
    "\t\tthread_deallocate(th_keys);\n"
    "\t}\n"
    "\tif (di_tlmm && di_gcc && di_qup &&\n"
    "\t    kernel_thread_start(daisy_touch_thread, NULL, &th_touch) == KERN_SUCCESS) {\n"
    "\t\tthread_deallocate(th_touch);\n"
    "\t}"
)
if old_th in src:
    src = src.replace(old_th, new_th, 1)

if "daisy_input_start(" in src and not re.search(
    r"vince_input_start\s*\([^)]*\)\s*\{.*?daisy_input_start\s*\(", src, re.S
):
    src, n = re.subn(
        r"(vince_input_start\s*\(\s*void\s*\)\s*\{[^\n]*\n(?:\s*if\s*\(input_started\)\s*\{?\s*return;?\s*\}?\s*\n)?)",
        r"\1\tdaisy_input_start();\n",
        src,
        count=1,
    )
    if n == 0:
        raise SystemExit("No se pudo insertar la llamada a daisy_input_start() en vince_input_start()")

p.write_text(src)
PY
