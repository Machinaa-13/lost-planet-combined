"""Turbo3 2026-12-24: the runner (scenarios\\run.py) gets a copy out of LP2's campaign menus and runs a refused scenario
again. Offline, with a made-up copy. python work\\merge\\test_lobby.py -> exit 0 = all ok"""
import argparse
import importlib.util
import json
import os
import sys
import tempfile

R = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),"scenarios")
sys.path.insert(0,R)
sp = importlib.util.spec_from_file_location("run_t",os.path.join(R,"run.py"))
run = importlib.util.module_from_spec(sp)
sp.loader.exec_module(run)
BAD=[]
def case(label,want,bail,back_ok,own_pid,late=False,self_made=False,report=False):
    st={"over":"","scene":"aArea_1_08","starts":0,"ran":[]}
    d=tempfile.mkdtemp(); fs=[]
    for n in("a","b","c"):
        f=os.path.join(d,n+".py"); open(f,"w").write("NAME='%s'\ndef run(s): pass\n"%n); fs.append(f)
    def one(p,copy,agent,speed=1.0):
        n=os.path.basename(p)[0]; st["ran"].append(n); bad=run.off_the_game(st["scene"]) or bool(st["over"])
        r={"scenario":n+".py","name":n,"verdict":"PASS","error":None,"checks":[{"name":"x","ok":True}],"warps":[],"warp_times":[("w",1)],"seconds":1,"numbers":{},"settle":{"ok":True}}
        if n=="b" and late and st["ran"].count("b")==1: st["scene"]="aCampaign"; bad=True
        if bad: r.update(verdict="ERROR",error="ScenarioError: warp dev: "+run.REFUSED+"; now in aCampaign",checks=[])
        if n=="a": 
            if report: st["over"]="the Action Report"
            elif not late: st["scene"]="aCampaign"
            if self_made: r.update(verdict="ERROR",error="ScenarioError: warp dev: "+run.REFUSED)
        return r
    run.run_one=one; run.history_add=lambda *a:None; run.door_up=lambda c:not own_pid
    run.scene_of=lambda c,a:st["scene"]
    run.screen_left=lambda c,a,cleared=False:st["over"]
    def back(c,a,over=""):
        if over!=st["over"]: return "wrong way out"
        if back_ok: st["scene"]="aArea_1_08"; st["over"]=""; return None
        return "warp title: unknown"
    def start(c): st["starts"]+=1; st["scene"]="aArea_1_08"; return 4242
    run.back_to_game=back; run.start_copy=start; run.quit_copy=lambda c,p:"closed"; run.time.sleep=lambda s:None
    run.copy_health=lambda *a:None; run.warp_stuck=lambda *a:None
    class W:
        def __init__(s,*a,**k): s.cur=None; s.notes=[]; s.stop=False
    run.Watchdog=W
    out=os.path.join(d,"o.json"); sys.argv=["run.py",d,"--copy","LP2z","--json",out]+(["--bail"] if bail else [])
    run.say=lambda s:None; rc=run.main(); j=json.load(open(out))
    notes=[r.get("left_in_menus") for r in j["results"] if r.get("left_in_menus")]
    got=(rc,"".join(st["ran"]),st["starts"],[r["verdict"] for r in j["results"]],bool(j.get("wedged")))
    ok=got==want and len(notes)==1 and "from %s after a.py"%("the Action Report" if report else "the lobby") in notes[0]
    print("ok  " if ok else "FAIL",label,"" if ok else (got,notes))
    if not ok: BAD.append(label)

def main():
    argparse.ArgumentParser(description=__doc__).parse_args()
    P3=["PASS"]*3
    case("left in the lobby: through the title",(0,"abc",0,P3,False),True,True,False)
    case("the test that went there itself keeps its error, no second run",(1,"abc",0,["ERROR","PASS","PASS"],False),True,True,False,self_made=True)
    case("refused at its first warp: once more",(0,"abbc",0,P3,False),True,True,False,late=True)
    case("no way through the title, own copy: fresh start",(0,"abc",2,P3,False),False,False,True)
    case("no way through the title, train: copy given back",(4,"a",0,["PASS","NOTRUN","NOTRUN"],True),True,False,False)
    case("a test leaves the Action Report up: closed through the title",(0,"abc",0,P3,False),True,True,False,report=True)
    return 1 if BAD else 0


if __name__ == "__main__":
    sys.exit(main())
