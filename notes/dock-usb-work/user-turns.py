import zstandard as zstd, os, re, sys, json
sys.stdout.reconfigure(encoding="utf-8",errors="replace")
base=r"C:\Users\<pc-user>\.dsh\sessions\--C-Users-<pc-user>-Documents-deepseek-harness-default-workspace--"
sid="session-fa5ee749-bc6b-419e-a226-96a65953281c"
p=os.path.join(base,sid,"session.v4.jsonl.zstd")
with open(p,"rb") as fh:
    data=zstd.ZstdDecompressor().stream_reader(fh).read().decode("utf-8","ignore")
for line in data.splitlines():
    if "user/message" not in line: continue
    try: ev=json.loads(line)
    except: continue
    if ev.get("type")!="user/message": continue
    d=ev.get("data",{}); seq=ev.get("seq"); turn=d.get("turn") if isinstance(d,dict) else None
    texts=[]
    def walk(o):
        if isinstance(o,dict):
            for k,v in o.items():
                if k in ("text","content") and isinstance(v,str): texts.append(v)
                else: walk(v)
        elif isinstance(o,list):
            for v in o: walk(v)
    walk(d)
    blob=" ".join(texts).strip()
    if turn and 110 <= turn <= 136:
        print(f"turn={turn} seq={seq}: {blob[:220]}")