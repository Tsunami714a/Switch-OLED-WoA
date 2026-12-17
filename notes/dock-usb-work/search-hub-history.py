import zstandard as zstd, os, re, sys, json
sys.stdout.reconfigure(encoding="utf-8",errors="replace")
base=r"C:\Users\<pc-user>\.dsh\sessions\--C-Users-<pc-user>-Documents-deepseek-harness-default-workspace--"
sid="session-fa5ee749-bc6b-419e-a226-96a65953281c"
p=os.path.join(base,sid,"session.v4.jsonl.zstd")
with open(p,"rb") as fh:
    data=zstd.ZstdDecompressor().stream_reader(fh).read().decode("utf-8","ignore")
lines=data.splitlines()
for i,line in enumerate(lines):
    if not any(t in line for t in ("Generic USB Hub","VID_057E&PID_200C","DockHubReady","DockPhase","HubOn","SwDockHub","old_hub","HubDelay")): continue
    try: ev=json.loads(line)
    except: continue
    typ=ev.get("type",""); seq=ev.get("seq"); d=ev.get("data",{})
    if typ not in ("assistant/message","tool/result","user/message"): continue
    texts=[]
    def walk(o):
        if isinstance(o,dict):
            for k,v in o.items():
                if k in ("text","content","reasoning") and isinstance(v,str): texts.append(v)
                else: walk(v)
        elif isinstance(o,list):
            for v in o: walk(v)
    walk(d)
    blob=" ".join(texts)
    if not blob: continue
    if ("Generic USB Hub" in blob or "VID_057E" in blob or "DockHubReady" in blob or "HubOn" in blob or "SwDockHub" in blob or "old_hub" in blob):
        print(f"-- seq={seq} type={typ} turn={d.get('turn') if isinstance(d,dict) else None} len={len(blob)}")
        for t in ["Generic USB Hub","VID_057E","DockHubReady","HubOn","SwDockHub","old_hub","DockPhase"]:
            for m in list(re.finditer(re.escape(t),blob))[:2]:
                a=max(0,m.start()-180); b=min(len(blob),m.end()+320)
                print("   [",t,"]",blob[a:b].replace("\n"," ")[:500])