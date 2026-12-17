import zstandard as zstd, os, re, sys, json, datetime
sys.stdout.reconfigure(encoding="utf-8",errors="replace")
base=r"C:\Users\<pc-user>\.dsh\sessions\--C-Users-<pc-user>-Documents-deepseek-harness-default-workspace--"
sid="session-fa5ee749-bc6b-419e-a226-96a65953281c"
p=os.path.join(base,sid,"session.v4.jsonl.zstd")
with open(p,"rb") as fh:
    data=zstd.ZstdDecompressor().stream_reader(fh).read().decode("utf-8","ignore")
lines=data.splitlines()
print("lines",len(lines))
for i,line in enumerate(lines):
    if "Generic USB Hub" not in line and "VID_057E&PID_200C" not in line and "DockHubReady" not in line: continue
    try: ev=json.loads(line)
    except: continue
    typ=ev.get("type",""); seq=ev.get("seq"); t=ev.get("time"); d=ev.get("data",{})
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
    for t in ["Generic USB Hub","VID_057E&PID_200C","DockHubReady"]:
        ms=list(re.finditer(re.escape(t),blob))
        if not ms: continue
        ts=datetime.datetime.fromtimestamp(t/1000).strftime("%m-%d %H:%M:%S") if isinstance(t,(int,float)) else "?"
        print(f"-- seq={seq} {ts} type={typ} turn={d.get('turn') if isinstance(d,dict) else None} [{t}] x{len(ms)}")
        for m in ms[:2]:
            a=max(0,m.start()-260); b=min(len(blob),m.end()+360)
            print("   ...",blob[a:b].replace("\n"," ")[:620])