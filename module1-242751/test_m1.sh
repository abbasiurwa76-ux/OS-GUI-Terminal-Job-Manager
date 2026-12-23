#!/usr/bin/env bash
# Owner: Farooq, 242751
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EXE="$ROOT/module1-242751/gtjm-exec"
if [[ -e /tmp/gtjm || -L /tmp/gtjm ]]; then
    echo "Close every GTJM engine before testing."
    exit 1
fi
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/logs"
export GTJM_ROOT="$TMP"
cat > "$TMP/tasks.sh" <<'TASKS'
# Owner: Farooq, 242751
sleep 0.4
printf hello | wc -c
echo BATCH_OK
TASKS
# Controlled historical samples for the ordering test, not experiment measurements.
printf '0|0|500|sleep 0.4\n0|0|5|echo BATCH_OK\n' > "$TMP/logs/history.log"
for policy in sjf mlfq; do
    printf 'batch %s %s\nexit\n' "$policy" "$TMP/tasks.sh" |
        timeout 15 "$EXE" --standalone > "$TMP/$policy.out" 2> "$TMP/$policy.err"
    grep -q '^BATCH_OK$' "$TMP/$policy.out"
    grep -q '^5$' "$TMP/$policy.out"
    grep -q 'Completed 3 tasks' "$TMP/$policy.out"
done
grep -m1 'Dispatch task' "$TMP/sjf.out" | grep -q 'task 3'
echo "[PASS] SJF chose the shortest historical prediction"
grep -q 'level 1' "$TMP/mlfq.out"
echo "[PASS] MLFQ preempted and demoted a long task"
python3 - "$TMP" <<'PY'
# Owner: Farooq, 242751
from pathlib import Path
import sys
root=Path(sys.argv[1])
for policy in ("sjf","mlfq"):
    lines=(root/f"{policy}.err").read_text().splitlines()
    started=[x.split("|")[2] for x in lines if x.startswith("@STAGE|")]
    reaped=[x.split("|")[1] for x in lines if x.startswith("@REAPED|")]
    assert len(started)==4 and sorted(started)==sorted(reaped)
print("[PASS] Every child of every scheduled pipeline reaped")
data=(root/"logs/batch-results.tsv").read_text().splitlines()
for policy in ("sjf","mlfq"):
    rows=[r.split("|") for r in data if r.startswith(policy+"|")]
    assert len(rows)==3 and all(r[5]=="0" for r in rows)
print("[PASS] Batch timing and exit-status data recorded")
PY
printf 'sleep 60\nsleep 60\n' > "$TMP/interrupt.sh"
python3 - "$EXE" "$TMP" <<'PY'
# Owner: Farooq, 242751
import os,sys,select,signal,subprocess,time
exe,root=sys.argv[1:]
p=subprocess.Popen([exe,"--standalone"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                   stderr=subprocess.PIPE,bufsize=0)
try:
    p.stdin.write(f"batch mlfq {root}/interrupt.sh\n".encode())
    end=time.monotonic()+5
    dispatched=False
    while time.monotonic()<end:
        ready,_,_=select.select([p.stdout],[],[],max(0,end-time.monotonic()))
        if not ready:break
        line=p.stdout.readline()
        if not line:break
        if b"Dispatch task" in line:dispatched=True;break
    assert dispatched
    os.kill(p.pid,signal.SIGINT)
    out,err=p.communicate(b"echo BATCH_INTERRUPT_OK\nexit\n",timeout=8)
    assert b"BATCH_INTERRUPT_OK" in out
    started=[x.split(b"|")[2] for x in err.splitlines() if x.startswith(b"@STAGE|")]
    reaped=[x.split(b"|")[1] for x in err.splitlines() if x.startswith(b"@REAPED|")]
    assert len(started)==3 and sorted(started)==sorted(reaped)
    print("[PASS] Ctrl+C terminates all scheduled batch groups and preserves executor")
finally:
    if p.poll() is None:
        p.terminate()
        try:p.wait(timeout=8)
        except subprocess.TimeoutExpired:p.kill();p.wait()
PY
[[ ! -e /tmp/gtjm ]]
echo "ALL BATCH SCHEDULER TESTS PASSED"
