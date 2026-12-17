import zstandard as zstd, os, re, sys, json
sys.stdout.reconfigure(encoding="utf-8",errors="replace")
base=r"C:\Users\<pc-user>\.dsh\sessions\--C-Users-<pc-user>-Documents-deepseek-harness-default-workspace--"
sid="session-fa5ee749-bc6b-419e-a226-96a65953281c"
p=os.path.join(base,sid,"session.v4.jsonl.zstd")
with open(p,"rb") as fh:
    data=zstd.ZstdDecompressor().stream_reader(fh).read().decode("utf-8","ignore")
for line in data.splitlines():
    if "DockHubReady" not in line and "DockPhase" not in line: continue
    try: ev=json.loads(line)
    except: continue
    typ=ev.get("type",""); seq=ev.get("seq"); d=ev.get("data",{})
    if typ!="tool/result": continue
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
    if "DockHubReady" not in blob and "DockPhase" not in blob: continue
    vals={}
    for k in ["DockPhase","DockProtocolStatus","DockConfigured","DockHubReady","DockNintendo","DockLanes","UsbcState","UsbcStatus1","UsbcStatus2","UsbcChanges","DpAltUp","DpAltDpStatus","DockHpdPin","DockHpd"]:
        m=re.search(r"\b"+k+r"\s+REG_DWORD\s+(0x[0-9a-fA-F]+)",blob)
        if m: vals[k]=m.group(1)
    hs=re.findall(r"^[0-9a-f]{64}$",blob,re.M)
    print(f"== seq={seq} turn={d.get('turn') if isinstance(d,dict) else None} hash={hs[:2]} {vals}")