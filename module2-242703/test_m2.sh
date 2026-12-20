#!/usr/bin/env bash
# Owner: Urwa, 242703
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EXE="$ROOT/m2_jobs/gtjm-jobd"
make -C "$ROOT/m2_jobs"
if [[ -e /tmp/gtjm || -L /tmp/gtjm ]]; then
    echo "Close all GTJM engines before testing; /tmp/gtjm already exists."
    exit 1
fi
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/logs"
export GTJM_ROOT="$TMP"
python3 - "$EXE" <<'PY'
# Owner: Urwa, 242703
import os, signal, subprocess, sys, threading, queue, time
from pathlib import Path
exe = sys.argv[1]
p = subprocess.Popen([exe,"--standalone"], stdin=subprocess.PIPE,
                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                     text=True, bufsize=1)
q = queue.Queue()
def reader():
    for line in p.stdout:
        q.put(line.strip())
threading.Thread(target=reader,daemon=True).start()
def wait(pred, seconds=6):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        try: line=q.get(timeout=max(0.01,end-time.monotonic()))
        except queue.Empty: break
        if pred(line): return line
    raise AssertionError("Expected event was not received")
def send(command):
    p.stdin.write(command+"\n")
    p.stdin.flush()
def snapshot():
    send("jobs")
    wait(lambda l:l=="@JOBS_BEGIN")
    rows={}
    while True:
        line=wait(lambda l:l.startswith("@JOB|") or l=="@JOBS_END")
        if line=="@JOBS_END": return rows
        f=line.split("|")
        rows[f[1]]=f
def state(job, expected):
    end=time.monotonic()+6
    while time.monotonic()<end:
        row=snapshot().get(job)
        if row and row[4]==expected: return row
        time.sleep(.08)
    raise AssertionError(f"{job} did not reach {expected}")
def submit(cmd):
    send("submit "+cmd)
    return wait(lambda l:l.startswith("@ADDED|")).split("|")[1]
try:
    wait(lambda l:l=="JOBD READY")
    j=submit("exec sleep 60")
    row=state(j,"Running")
    assert int(row[2])==int(row[3])>0
    send("stop "+j); state(j,"Stopped")
    send("continue "+j); state(j,"Running")
    send("kill "+j); row=state(j,"Killed")
    assert int(row[8])==9 and int(row[7])==137
    print("[PASS] Running → Stopped → Running → Killed")

    j=submit("exec sleep 60")
    row=state(j,"Running")
    os.kill(int(row[2]),signal.SIGKILL)
    row=state(j,"Killed")
    assert int(row[8])==9
    print("[PASS] External SIGKILL reaped by SIGCHLD thread")

    ids=[submit("exec sleep 60") for _ in range(5)]
    rows=snapshot()
    assert sum(rows[j][4]=="Running" for j in ids)==4
    assert rows[ids[4]][4]=="Queued"
    send("kill "+ids[0]); state(ids[0],"Killed")
    state(ids[4],"Running")
    print("[PASS] Four-slot semaphore and automatic admission")

    send("policy rr")
    wait(lambda l:l.startswith("@SLICE|") and l.endswith("|rr"))
    send("policy priority")
    wait(lambda l:l.startswith("@SLICE|") and l.endswith("|priority"))
    print("[PASS] RR and Priority+Aging scheduler selection")

    for j in ids[1:]:
        send("kill "+j)
        state(j,"Killed")

    stub=subprocess.run([exe,"--stub","echo FIFO_OK"],text=True,
                        capture_output=True,timeout=20)
    assert stub.returncode==0, stub.stderr
    assert "|DONE|0" in stub.stdout, stub.stdout
    rows=snapshot()
    row=next(r for r in rows.values() if r[10]=="echo FIFO_OK")
    assert "FIFO_OK" in Path(row[11]).read_text()
    print("[PASS] FIFO submission, completion event and per-job log")

    j=submit("exec sleep 60")
    row=state(j,"Running")
    pid=int(row[2])
    os.kill(p.pid,signal.SIGUSR1)
    wait(lambda l:l=="@JOBS_BEGIN")
    wait(lambda l:l=="@JOBS_END")
    print("[PASS] SIGUSR1 table refresh")
    os.kill(p.pid,signal.SIGINT)
    assert p.wait(timeout=8)==0
    assert not Path("/proc",str(pid)).exists()
    assert not Path("/tmp/gtjm").exists()
    print("[PASS] SIGINT shutdown, child reaping and FIFO cleanup")
    print("ALL MODULE 2 TESTS PASSED")
finally:
    if p.poll() is None:
        p.terminate()
        try: p.wait(timeout=8)
        except subprocess.TimeoutExpired:
            p.kill(); p.wait()
PY
