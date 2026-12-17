import zstandard as zstd, os, re, sys, json
sys.stdout.reconfigure(encoding="utf-8",errors="replace")
base=r"C:\Users\<pc-user>\.dsh\sessions\--C-Users-<pc-user>-Documents-deepseek-harness-default-workspace--"
p=os.path.join(base,"session-fa5ee749-bc6b-419e-a226-96a65953281c","session.v4.jsonl.zstd")
with open(p,"rb") as fh:
    data=zstd.ZstdDecompressor().stream_reader(fh).read().decode("utf-8","ignore")
for line in data.splitlines():
    if "DockHpd" not in line: continue
    try: ev=json.loads(line)
    except: continue
    if ev.get("type")!="tool/result": continue
    d=ev.get("data",{})
    texts=[]
    def walk(o):
        if isinstance(o,dict):
            for k,v in o.items():
                if k in ("text","content") and isinstance(v,str): texts.append(v)
                else: walk(v)
        elif isinstance(o,list):
            for v in o: walk(v)
    walk(d); blob=" ".join(texts)
    vals={k:re.search(r"\b"+k+r"\s+REG_DWORD\s+(0x[0-9a-fA-F]+)",blob).group(1) for k in ["DockHpd","DockHpdPin","DockHpdValue","DockHpdRead1","DockOpenStatus","DockHpdRead2"] if re.search(r"\b"+k+r"\s+REG_DWORD\s+(0x[0-9a-fA-F]+)",blob)}
    if vals: print(f"seq={ev.get('seq')} turn={d.get('turn') if isinstance(d,dict) else None} {vals}")