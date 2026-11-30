r"""DebugKit 2026-11-29: the debugging aids in the DLL each do their job (notes\door.md "DebugKit").

1. memory watch: `memory log` writes a `memory (door):` line with the largest free block; raising the warning
   threshold above it (`memory low 4096`) raises the WARNING + door event mem_low; back to 256 clears it.
2. first-chance faults: `faults test` makes a caught write to 0x00000010 inside our own __try: the vectored handler
   logs it (`first-chance #n: 0xC0000005 ... write 0x00000010`), `faults` lists it, event first_chance.
3. spike watch: `spikes test 250` sleeps the game thread 250 ms at the next safe point: the frame is sampled and
   logged (`spike: ... ms`), event frame_spike, `read spikes` blames a wait (Sleep / NtDelayExecution) and our scope
   "debugkit test spike", and `read frametimes` carries the blame on that spike.
4. net log: `netlog on` points LP2's network library prints at LPC.log; `netlog test` calls slot +0x20 with the exe's
   own close-leave string: a `game net info 3:` line and the connection-lost caller scan (event net_lost).
The game answers afterwards and no crash report appeared. ~20 s, anywhere."""
import os

NAME = "DebugKit: memory report, caught fault logged, forced spike blamed, LP2 net log + connection-lost callers"
NEEDS = None
TAGS = ("debugkit",)
XFAIL = None


def crash_files(s):
    d = os.path.join(s.call("status").get("game_dir", ""), "crash")
    try:
        return set(f for f in os.listdir(d) if f.endswith(".txt"))
    except OSError:
        return set()


def run(s):
    before = crash_files(s)
    st = s.call("debugkit")
    s.check("debugkit door command answers", st.get("ok"), memory=st.get("memory_watch"), faults=st.get("first_chance"),
            spikes=st.get("spike_watch"))

    # 1. memory
    m = s.ok("memory", "log").get("memory", {})
    s.number("largest_free_mb", m.get("largest_free_mb", 0), " MB")
    s.number("free_mb", m.get("free_mb", 0), " MB")
    s.check("memory report: free space and largest free block read", m.get("free_mb", 0) > 64 and m.get("largest_free_mb", 0) > 16,
            free=m.get("free_mb"), largest=m.get("largest_free_mb"), walk_ms=m.get("walk_ms"))
    seq = s.event_seq()
    s.ok("memory", "low", 4096)
    s.cleanups.append(lambda: s.call("memory", "low", 256))
    ev = s.wait_event("mem_low", since=seq, timeout=5)
    s.check("mem_low event when the largest free block is under the threshold", ev.get("ok"),
            largest=(ev.get("event") or {}).get("largest_free_mb"))
    s.ok("memory", "low", 256)

    # 2. first-chance fault
    seq = s.event_seq()
    t = s.ok("faults", "test")
    ev = s.wait_event("first_chance", since=seq, timeout=5)
    f = s.ok("faults")
    hit = [x for x in f.get("list", []) if x.get("code") == "0xC0000005" and x.get("address") == "0x00000010"]
    s.check("the caught test fault was swallowed by its __except", t.get("caught"))
    s.check("first-chance log: the swallowed fault is listed (write 0x00000010)", bool(hit) and hit[0].get("access") == "write",
            at=hit[0].get("at") if hit else None, total=f.get("total"))
    # a site already listed by an earlier run of this scenario raises no new event: the list is the real check
    s.check("first_chance event (or the site was already known)", ev.get("ok") or (hit and hit[0].get("count", 0) > 1))

    # 3. frame spike
    if st.get("spike_watch"):
        seq = s.event_seq()
        s.ok("spikes", "test", 250)
        ev = s.wait_event("frame_spike", since=seq, timeout=10)
        e = ev.get("event") or {}
        s.number("spike_ms", e.get("ms", 0), " ms")
        s.check("frame_spike event for the forced 250 ms frame", ev.get("ok") and e.get("ms", 0) >= 200, ms=e.get("ms"))
        r = s.ok("read", "spikes")
        sp = [x for x in r.get("spikes", []) if x.get("frame") == e.get("frame")]
        x = sp[0] if sp else {}
        selfs = " ".join(n.get("name", "") for n in x.get("self", []))
        ours = {n.get("name"): n.get("ms", 0) for n in x.get("ours", [])}
        s.check("blame: the game thread was sampled in a wait (Sleep / NtDelayExecution)",
                x.get("game_samples", 0) >= 20 and ("Delay" in selfs or "Sleep" in selfs) and x.get("wait_pct", 0) >= 80,
                samples=x.get("game_samples"), top_self=selfs, wait_pct=x.get("wait_pct"))
        s.check("blame: our 'debugkit test spike' scope holds the 250 ms", ours.get("debugkit test spike", 0) >= 200,
                scope_ms=ours.get("debugkit test spike"))
        o = r.get("overhead", {})
        s.number("frame_boundary_avg_us", o.get("frame_boundary_avg_us", 0), " us")
        s.number("sampler_cpu_ms", o.get("sampler_cpu_ms", 0), " ms")
        ft = s.ok("read", "frametimes")
        withb = [y for y in ft.get("spikes", []) if y.get("blame")]
        s.check("read frametimes: the spike carries its blame", any(y.get("ms", 0) >= 200 for y in withb), n=len(withb))
    else:
        s.check("spike watch on in this copy ([Dev] SpikeWatch / NoActivate=1)", False)

    # 3b. DebugKit2 2026-11-30: the sampler on threads with bad frame pointers (LP2m's crash: EBP = 0xFFFFFFFF) and on a
    # thread that exits while it is sampled: every sample taken, no fault, the game goes on
    if st.get("spike_watch"):
        t = s.ok("spikes", "selftest", 300)
        bad = [c for c in t.get("cases", []) if not c.get("ok")]
        s.check("sampler self test: EBP 0xFFFFFFFF / 0xFFFFFFF8 / 0 ... and an exiting thread sampled without a fault",
                t.get("pass") and not bad, bad=bad[:2])

    # 4. LP2 net log
    was = s.call("netlog").get("on")
    on = s.call("netlog", "on")
    if not was:
        s.cleanups.append(lambda: s.call("netlog", "off"))
    s.check("netlog on", on.get("ok"), slots=on.get("slots"), chained=on.get("chained"), error=on.get("error"))
    s.check("the network library singleton has the expected vtable (0x016D6460)", on.get("library_vtable_expected"),
            library=on.get("library"), vtable=on.get("library_vtable"))
    seq = s.event_seq()
    s.ok("netlog", "test")
    ev = s.wait_event("net_lost", since=seq, timeout=5)
    tail = s.ok("netlog", "tail", 10).get("tail", [])
    s.check("game net line from slot +0x20 (close-leave, level 3)", any("close-leave" in l and l.startswith("info 3") for l in tail),
            tail=tail[-2:])
    cal = (ev.get("event") or {}).get("callers", "")
    s.check("connection lost: caller chain logged with LP2's frame code (net_lost event)", ev.get("ok") and bool(cal),
            callers=cal[:200])

    # still alive, no crash report
    s.check("the game answers", s.call("ping").get("ok"))
    s.check("no new crash report", crash_files(s) == before, new=sorted(crash_files(s) - before))
