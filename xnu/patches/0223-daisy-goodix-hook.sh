#!/usr/bin/env bash
set -euo pipefail
TARGET="${1:-bsd/dev/vince_input.c}"
[ -f "$TARGET" ] || exit 0

python3 - "$TARGET" <<'PY'
import sys
from pathlib import Path

p = Path(sys.argv[1])
src = p.read_text()

old = (
    "\tthread_t th = THREAD_NULL;\n"
    "\tif (di_tlmm && kernel_thread_start(daisy_keys_thread, NULL, &th) == KERN_SUCCESS) {\n"
    "\t\tthread_deallocate(th);\n"
    "\t}\n"
    "\tif (di_tlmm && di_gcc && di_qup &&\n"
    "\t    kernel_thread_start(daisy_touch_thread, NULL, &th) == KERN_SUCCESS) {\n"
    "\t\tthread_deallocate(th);\n"
    "\t}"
)
new = (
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
if old in src:
    src = src.replace(old, new, 1)
    p.write_text(src)
PY
