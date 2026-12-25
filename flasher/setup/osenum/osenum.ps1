# osenum.ps1 -- CCD dump / validate / apply(external-only, auto-revert) / revert
# ASCII only. Must run in the ACTIVE CONSOLE session (see Run-InConsole, section 3.3).
param(
  [ValidateSet('dump','validate','apply','revert')][string]$Mode = 'dump',
  [int]$Variant = 1,        # 1 path-only USE_SUPPLIED|ALLOW_CHANGES, 2 TOPOLOGY_SUPPLIED, 3 path+modes ALLOW_CHANGES, 4 path+modes strict
  [int]$Target = 1,         # VidPn target id of the dock (= KMD Dock.Target / ChildUid 1)
  [int]$Width = 1280,       # source width for variants 3/4: 1280 or 1920
  [int]$KeepSeconds = 45,   # apply: auto-revert after N s unless $Dir\keep exists
  [switch]$Fast,            # apply: skip trace/dump and the 3 s settle wait (for the resident watcher)
  [string]$Dir = 'C:\Users\Public\osenum'
)
$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Force -Path $Dir | Out-Null
$log = Join-Path $Dir ('{0}-{1:yyyyMMdd-HHmmss}.txt' -f $Mode, (Get-Date))
function W([string]$s) { Add-Content -Path $log -Value $s -Encoding UTF8 }

$src = @'
using System;
using System.IO;
using System.Text;
using System.Runtime.InteropServices;

public static class Ccd
{
    public const uint QDC_ALL_PATHS = 1, QDC_ONLY_ACTIVE_PATHS = 2, QDC_DATABASE_CURRENT = 4;
    public const uint SDC_TOPOLOGY_INTERNAL = 1, SDC_TOPOLOGY_CLONE = 2, SDC_TOPOLOGY_EXTEND = 4, SDC_TOPOLOGY_EXTERNAL = 8;
    public const uint SDC_TOPOLOGY_SUPPLIED = 0x10, SDC_USE_SUPPLIED_DISPLAY_CONFIG = 0x20, SDC_VALIDATE = 0x40, SDC_APPLY = 0x80;
    public const uint SDC_SAVE_TO_DATABASE = 0x200, SDC_ALLOW_CHANGES = 0x400, SDC_ALLOW_PATH_ORDER_CHANGES = 0x2000;
    public const uint PATH_ACTIVE = 1, IDX_INVALID = 0xFFFFFFFF;

    [StructLayout(LayoutKind.Sequential)] public struct LUID { public uint Low; public int High; }
    [StructLayout(LayoutKind.Sequential)] public struct RATIONAL { public uint Num; public uint Den; }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_SOURCE { public LUID adapterId; public uint id; public uint modeInfoIdx; public uint statusFlags; }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_TARGET
    {
        public LUID adapterId; public uint id; public uint modeInfoIdx; public uint outputTechnology;
        public uint rotation; public uint scaling; public RATIONAL refreshRate; public uint scanLineOrdering;
        public int targetAvailable; public uint statusFlags;
    }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_INFO { public PATH_SOURCE src; public PATH_TARGET tgt; public uint flags; }
    [StructLayout(LayoutKind.Explicit, Size = 64)] public struct MODE_INFO
    {
        [FieldOffset(0)] public uint infoType; [FieldOffset(4)] public uint id; [FieldOffset(8)] public LUID adapterId;
        [FieldOffset(16)] public ulong pixelRate;
        [FieldOffset(24)] public uint hNum; [FieldOffset(28)] public uint hDen;
        [FieldOffset(32)] public uint vNum; [FieldOffset(36)] public uint vDen;
        [FieldOffset(40)] public uint activeCx; [FieldOffset(44)] public uint activeCy;
        [FieldOffset(48)] public uint totalCx; [FieldOffset(52)] public uint totalCy;
        [FieldOffset(56)] public uint videoStandard; [FieldOffset(60)] public uint scanLine;
        [FieldOffset(16)] public uint srcW; [FieldOffset(20)] public uint srcH;
        [FieldOffset(24)] public uint srcFmt; [FieldOffset(28)] public int srcX; [FieldOffset(32)] public int srcY;
    }
    [StructLayout(LayoutKind.Sequential)] public struct HEADER { public uint type; public uint size; public LUID adapterId; public uint id; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] public struct TARGET_NAME
    {
        public HEADER h; public uint flags; public uint tech; public ushort edidMfg; public ushort edidProd; public uint connector;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string friendly;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string path;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] public struct SOURCE_NAME
    {
        public HEADER h; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string gdi;
    }
    [StructLayout(LayoutKind.Sequential)] public struct BASE_TYPE { public HEADER h; public uint baseTech; }
    [StructLayout(LayoutKind.Explicit, Size = 80)] public struct PREFERRED
    {
        [FieldOffset(0)] public HEADER h; [FieldOffset(20)] public uint width; [FieldOffset(24)] public uint height;
        [FieldOffset(32)] public ulong pixelRate; [FieldOffset(40)] public uint hNum; [FieldOffset(44)] public uint hDen;
        [FieldOffset(48)] public uint vNum; [FieldOffset(52)] public uint vDen;
        [FieldOffset(56)] public uint activeCx; [FieldOffset(60)] public uint activeCy;
        [FieldOffset(64)] public uint totalCx; [FieldOffset(68)] public uint totalCy;
        [FieldOffset(72)] public uint videoStandard; [FieldOffset(76)] public uint scanLine;
    }

    [DllImport("user32.dll")] static extern int GetDisplayConfigBufferSizes(uint flags, out uint numPath, out uint numMode);
    [DllImport("user32.dll")] static extern int QueryDisplayConfig(uint flags, ref uint numPath, [Out] PATH_INFO[] paths, ref uint numMode, [Out] MODE_INFO[] modes, IntPtr topology);
    [DllImport("user32.dll", EntryPoint = "QueryDisplayConfig")] static extern int QueryDisplayConfigDb(uint flags, ref uint numPath, [Out] PATH_INFO[] paths, ref uint numMode, [Out] MODE_INFO[] modes, out uint topology);
    [DllImport("user32.dll")] static extern int SetDisplayConfig(uint numPath, [In] PATH_INFO[] paths, uint numMode, [In] MODE_INFO[] modes, uint flags);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref TARGET_NAME r);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref SOURCE_NAME r);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref BASE_TYPE r);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref PREFERRED r);
    [DllImport("kernel32.dll")] static extern uint WTSGetActiveConsoleSessionId();
    [DllImport("kernel32.dll")] static extern uint GetCurrentProcessId();
    [DllImport("kernel32.dll")] static extern bool ProcessIdToSessionId(uint pid, out uint sid);
    [DllImport("user32.dll")] static extern IntPtr OpenInputDesktop(uint flags, bool inherit, uint access);
    [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr h);

    public static string Err(int rc)
    {
        switch (rc)
        {
            case 0: return "OK";
            case 5: return "ERROR_ACCESS_DENIED";
            case 31: return "ERROR_GEN_FAILURE";
            case 50: return "ERROR_NOT_SUPPORTED";
            case 87: return "ERROR_INVALID_PARAMETER";
            case 122: return "ERROR_INSUFFICIENT_BUFFER";
            case 1610: return "ERROR_BAD_CONFIGURATION";
            default: return "?";
        }
    }

    public static bool InConsole()
    {
        uint sid;
        if (!ProcessIdToSessionId(GetCurrentProcessId(), out sid)) return false;
        if (sid != WTSGetActiveConsoleSessionId()) return false;
        IntPtr d = OpenInputDesktop(0, false, 0x0100);
        if (d == IntPtr.Zero) return false;
        CloseDesktop(d);
        return true;
    }

    public static string Session()
    {
        uint sid;
        ProcessIdToSessionId(GetCurrentProcessId(), out sid);
        return string.Format("session={0} consoleSession={1} inConsole={2}", sid, WTSGetActiveConsoleSessionId(), InConsole());
    }

    static int Query(uint flags, out PATH_INFO[] p, out MODE_INFO[] m, out uint topo)
    {
        p = new PATH_INFO[0]; m = new MODE_INFO[0]; topo = 0;
        int rc = 122;
        for (int i = 0; i < 5 && rc == 122; i++)
        {
            uint np, nm;
            rc = GetDisplayConfigBufferSizes(flags, out np, out nm);
            if (rc != 0) return rc;
            p = new PATH_INFO[np]; m = new MODE_INFO[nm];
            if ((flags & QDC_DATABASE_CURRENT) != 0) rc = QueryDisplayConfigDb(flags, ref np, p, ref nm, m, out topo);
            else rc = QueryDisplayConfig(flags, ref np, p, ref nm, m, IntPtr.Zero);
            if (rc == 0) { Array.Resize(ref p, (int)np); Array.Resize(ref m, (int)nm); }
        }
        return rc;
    }

    static HEADER Hdr(uint type, Type t, LUID a, uint id)
    {
        HEADER h = new HEADER();
        h.type = type; h.size = (uint)Marshal.SizeOf(t); h.adapterId = a; h.id = id;
        return h;
    }

    static string TargetInfo(LUID a, uint id)
    {
        TARGET_NAME n = new TARGET_NAME(); n.h = Hdr(2, typeof(TARGET_NAME), a, id);
        int rc = DisplayConfigGetDeviceInfo(ref n);
        BASE_TYPE b = new BASE_TYPE(); b.h = Hdr(6, typeof(BASE_TYPE), a, id);
        int rcb = DisplayConfigGetDeviceInfo(ref b);
        PREFERRED pr = new PREFERRED(); pr.h = Hdr(3, typeof(PREFERRED), a, id);
        int rcp = DisplayConfigGetDeviceInfo(ref pr);
        return string.Format(
            "    TARGET_NAME rc={0} flags=0x{1:X} tech=0x{2:X} edid={3:X4}:{4:X4} conn={5} name='{6}' path='{7}'\r\n" +
            "    BASE_TYPE rc={8} baseTech=0x{9:X}\r\n" +
            "    PREFERRED rc={10} {11}x{12} active={13}x{14} total={15}x{16} pclk={17} v={18}/{19} vss=0x{20:X} scan={21}\r\n",
            rc, n.flags, n.tech, n.edidMfg, n.edidProd, n.connector, n.friendly, n.path,
            rcb, b.baseTech,
            rcp, pr.width, pr.height, pr.activeCx, pr.activeCy, pr.totalCx, pr.totalCy, pr.pixelRate, pr.vNum, pr.vDen, pr.videoStandard, pr.scanLine);
    }

    static string SourceInfo(LUID a, uint id)
    {
        SOURCE_NAME s = new SOURCE_NAME(); s.h = Hdr(1, typeof(SOURCE_NAME), a, id);
        int rc = DisplayConfigGetDeviceInfo(ref s);
        return string.Format("    SOURCE_NAME rc={0} gdi='{1}'\r\n", rc, s.gdi);
    }

    static string Describe(PATH_INFO[] p, MODE_INFO[] m)
    {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < p.Length; i++)
        {
            PATH_INFO x = p[i];
            sb.AppendFormat("path[{0}] flags=0x{1:X} luid={2:X8}:{3:X8} src(id={4} modeIdx=0x{5:X} st=0x{6:X}) tgt(id={7} modeIdx=0x{8:X} tech=0x{9:X} rot={10} scale={11} refresh={12}/{13} scan={14} available={15} st=0x{16:X})\r\n",
                i, x.flags, x.tgt.adapterId.High, x.tgt.adapterId.Low, x.src.id, x.src.modeInfoIdx, x.src.statusFlags,
                x.tgt.id, x.tgt.modeInfoIdx, x.tgt.outputTechnology, x.tgt.rotation, x.tgt.scaling,
                x.tgt.refreshRate.Num, x.tgt.refreshRate.Den, x.tgt.scanLineOrdering, x.tgt.targetAvailable, x.tgt.statusFlags);
            sb.Append(TargetInfo(x.tgt.adapterId, x.tgt.id));
            sb.Append(SourceInfo(x.src.adapterId, x.src.id));
        }
        for (int i = 0; i < m.Length; i++)
        {
            MODE_INFO y = m[i];
            if (y.infoType == 1)
                sb.AppendFormat("mode[{0}] SOURCE id={1} {2}x{3} fmt={4} pos=({5},{6})\r\n", i, y.id, y.srcW, y.srcH, y.srcFmt, y.srcX, y.srcY);
            else if (y.infoType == 2)
                sb.AppendFormat("mode[{0}] TARGET id={1} active={2}x{3} total={4}x{5} pclk={6} h={7}/{8} v={9}/{10} vss=0x{11:X} scan={12}\r\n",
                    i, y.id, y.activeCx, y.activeCy, y.totalCx, y.totalCy, y.pixelRate, y.hNum, y.hDen, y.vNum, y.vDen, y.videoStandard, y.scanLine);
            else
                sb.AppendFormat("mode[{0}] type={1} id={2}\r\n", i, y.infoType, y.id);
        }
        return sb.ToString();
    }

    public static string Dump()
    {
        StringBuilder sb = new StringBuilder();
        sb.AppendLine(Session());
        uint[] fl = new uint[] { QDC_ALL_PATHS, QDC_ONLY_ACTIVE_PATHS, QDC_DATABASE_CURRENT };
        foreach (uint f in fl)
        {
            PATH_INFO[] p; MODE_INFO[] m; uint topo;
            int rc = Query(f, out p, out m, out topo);
            sb.AppendFormat("=== QDC flags=0x{0:X} rc={1} {2} paths={3} modes={4} topologyId=0x{5:X}\r\n", f, rc, Err(rc), p.Length, m.Length, topo);
            if (rc == 0) sb.Append(Describe(p, m));
        }
        return sb.ToString();
    }

    public static string TopologyProbe()
    {
        StringBuilder sb = new StringBuilder();
        uint[] t = new uint[] { SDC_TOPOLOGY_INTERNAL, SDC_TOPOLOGY_CLONE, SDC_TOPOLOGY_EXTEND, SDC_TOPOLOGY_EXTERNAL };
        foreach (uint f in t)
        {
            int rc = SetDisplayConfig(0, null, 0, null, f | SDC_VALIDATE);
            sb.AppendFormat("VALIDATE topology=0x{0:X} rc={1} {2}\r\n", f, rc, Err(rc));
        }
        return sb.ToString();
    }

    public static int Submit(int variant, uint targetId, uint width, bool apply, StringBuilder log)
    {
        PATH_INFO[] all; MODE_INFO[] am; uint topo;
        int rc = Query(QDC_ALL_PATHS, out all, out am, out topo);
        if (rc != 0) { log.AppendFormat("QDC_ALL_PATHS rc={0} {1}\r\n", rc, Err(rc)); return rc; }
        int k = -1;
        for (int i = 0; i < all.Length; i++) if (all[i].tgt.id == targetId) { k = i; break; }
        if (k < 0) { log.AppendLine("target id not present in QDC_ALL_PATHS: CCD does not expose this target"); return -1; }
        PATH_INFO x = all[k];
        log.AppendFormat("base path[{0}] src={1} tgt={2} available={3} tech=0x{4:X} flags=0x{5:X}\r\n",
            k, x.src.id, x.tgt.id, x.tgt.targetAvailable, x.tgt.outputTechnology, x.flags);
        x.flags = PATH_ACTIVE;
        x.src.statusFlags = 0; x.tgt.statusFlags = 0;
        x.src.modeInfoIdx = IDX_INVALID; x.tgt.modeInfoIdx = IDX_INVALID;
        x.tgt.rotation = 1;                 // IDENTITY: dock path supports identity only
        x.tgt.scaling = 1;                  // IDENTITY
        x.tgt.refreshRate.Num = 0; x.tgt.refreshRate.Den = 0;
        x.tgt.scanLineOrdering = 0;         // UNSPECIFIED (required with refresh 0/0)
        PATH_INFO[] p = new PATH_INFO[] { x };
        MODE_INFO[] m = null;
        uint flags = apply ? SDC_APPLY : SDC_VALIDATE;
        if (variant == 1) flags |= SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES;
        else if (variant == 2) flags |= SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES;
        else
        {
            uint w = width == 1920 ? 1920u : 1280u, h = w == 1920 ? 1080u : 720u;
            bool fhd = w == 1920;
            m = new MODE_INFO[2];
            m[0].infoType = 1; m[0].id = x.src.id; m[0].adapterId = x.src.adapterId;
            m[0].srcW = w; m[0].srcH = h; m[0].srcFmt = 4; m[0].srcX = 0; m[0].srcY = 0;   // 4 = DISPLAYCONFIG_PIXELFORMAT_32BPP
            m[1].infoType = 2; m[1].id = x.tgt.id; m[1].adapterId = x.tgt.adapterId;
            PREFERRED pr = new PREFERRED(); pr.h = Hdr(3, typeof(PREFERRED), x.tgt.adapterId, x.tgt.id);
            int rcp = DisplayConfigGetDeviceInfo(ref pr);
            bool usePreferred = rcp == 0 && pr.activeCx == w && pr.activeCy == h;
            if (usePreferred)
            {
                m[1].pixelRate = pr.pixelRate; m[1].hNum = pr.hNum; m[1].hDen = pr.hDen; m[1].vNum = pr.vNum; m[1].vDen = pr.vDen;
                m[1].activeCx = pr.activeCx; m[1].activeCy = pr.activeCy; m[1].totalCx = pr.totalCx; m[1].totalCy = pr.totalCy;
                m[1].videoStandard = pr.videoStandard; m[1].scanLine = pr.scanLine;
            }
            else
            {
                m[1].pixelRate = fhd ? 148500000UL : 74250000UL;
                m[1].hNum = fhd ? 67500u : 45000u; m[1].hDen = 1; m[1].vNum = 60; m[1].vDen = 1;
                m[1].activeCx = w; m[1].activeCy = h; m[1].totalCx = fhd ? 2200u : 1650u; m[1].totalCy = fhd ? 1125u : 750u;
                m[1].videoStandard = 255; m[1].scanLine = 1;    // D3DKMDT_VSS_OTHER, PROGRESSIVE
            }
            p[0].src.modeInfoIdx = 0; p[0].tgt.modeInfoIdx = 1;
            p[0].tgt.refreshRate.Num = m[1].vNum; p[0].tgt.refreshRate.Den = m[1].vDen; p[0].tgt.scanLineOrdering = m[1].scanLine;
            flags |= SDC_USE_SUPPLIED_DISPLAY_CONFIG;
            if (variant == 3) flags |= SDC_ALLOW_CHANGES;
            log.AppendFormat("explicit modes: source {0}x{1}, target from {2} (preferred rc={3} {4}x{5})\r\n",
                w, h, usePreferred ? "PREFERRED" : "CEA table", rcp, pr.activeCx, pr.activeCy);
        }
        rc = SetDisplayConfig(1, p, m == null ? 0u : (uint)m.Length, m, flags);
        log.AppendFormat("SetDisplayConfig variant={0} flags=0x{1:X} rc={2} {3}\r\n", variant, flags, rc, Err(rc));
        return rc;
    }

    static byte[] Raw(object o)
    {
        int n = Marshal.SizeOf(o); byte[] b = new byte[n]; IntPtr h = Marshal.AllocHGlobal(n);
        try { Marshal.StructureToPtr(o, h, false); Marshal.Copy(h, b, 0, n); } finally { Marshal.FreeHGlobal(h); }
        return b;
    }
    static object Cook(byte[] b, Type t)
    {
        IntPtr h = Marshal.AllocHGlobal(b.Length);
        try { Marshal.Copy(b, 0, h, b.Length); return Marshal.PtrToStructure(h, t); } finally { Marshal.FreeHGlobal(h); }
    }

    public static int Save(string file)
    {
        PATH_INFO[] p; MODE_INFO[] m; uint t;
        int rc = Query(QDC_ONLY_ACTIVE_PATHS, out p, out m, out t);
        if (rc != 0) return rc;
        using (BinaryWriter w = new BinaryWriter(File.Create(file)))
        {
            w.Write(p.Length); w.Write(m.Length);
            foreach (PATH_INFO x in p) w.Write(Raw(x));
            foreach (MODE_INFO y in m) w.Write(Raw(y));
        }
        return 0;
    }

    public static int Revert(string file, StringBuilder log)
    {
        int rc;
        if (File.Exists(file))
        {
            PATH_INFO[] p; MODE_INFO[] m;
            using (BinaryReader r = new BinaryReader(File.OpenRead(file)))
            {
                int np = r.ReadInt32(), nm = r.ReadInt32();
                int sp = Marshal.SizeOf(typeof(PATH_INFO)), sm = Marshal.SizeOf(typeof(MODE_INFO));
                p = new PATH_INFO[np]; m = new MODE_INFO[nm];
                for (int i = 0; i < np; i++) p[i] = (PATH_INFO)Cook(r.ReadBytes(sp), typeof(PATH_INFO));
                for (int i = 0; i < nm; i++) m[i] = (MODE_INFO)Cook(r.ReadBytes(sm), typeof(MODE_INFO));
            }
            rc = SetDisplayConfig((uint)p.Length, p, (uint)m.Length, m, SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES);
            log.AppendFormat("revert(saved active config) rc={0} {1}\r\n", rc, Err(rc));
            if (rc == 0) return 0;
        }
        rc = SetDisplayConfig(0, null, 0, null, SDC_APPLY | SDC_TOPOLOGY_INTERNAL);
        log.AppendFormat("revert(SDC_TOPOLOGY_INTERNAL) rc={0} {1}\r\n", rc, Err(rc));
        return rc;
    }
}
'@
Add-Type -TypeDefinition $src -Language CSharp

$kmd = 'HKLM:\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters'
$names = @('KmdBuild','BootId','BootTargetId','BootAcpiId','DockChildren','QChildRelationsCount','QChildRelationsDock','QChildUid1',
  'QChildStatusCalls','QChildStatusConnected','QDevDescUid','RecModesTarget','ChildIndicated','ChildIndicatedCount','ChildIndicateReturn','ConnectIndicated',
  'IsSupVidPnPaths','IsSupVidPnResult','IsSupVidPnReason','IsSupVidPnTarget0','IsSupVidPnTarget1','IsSupVidPnSrc0','IsSupVidPnSrc1',
  'IsSupVidPnRot0','IsSupVidPnRot1','IsSupVidPnScale0','IsSupVidPnScale1','IsSupExtCount','IsSupExtSrc','IsSupExtTgt','IsSupExtStatus',
  'EnumCount','EnumPaths','EnumPathsMax','EnumTarget','EnumTarget0','EnumTarget1','EnumPivot','EnumResult','EnumSawTarget1',
  'SetTimingsSeen','SetTimingsPathCount','SetTimingsActiveCount','SetTimingsActiveTarget','SetTimingsDeactivateStatus','set_timings',
  'DockSetTargetTarget','DockSetTargetExternal','DockSetTargetMode','DockSetTargetMappedMode','DockSetTargetResult','DockSetTargetOpenStatus',
  'DockLinkFailures','DockLinkRetryMs','DockLinkTrained','DockSelected','DockHpd','DockOnline','DockConnected','DockModes','DockEdidResult','DockModeFallback')
function Traces([string]$tag) {
  $p = Get-ItemProperty $kmd -ErrorAction SilentlyContinue
  W ('--- KMD traces ({0}) {1:HH:mm:ss}' -f $tag, (Get-Date))
  foreach ($n in $names) {
    $v = $p.$n
    if ($null -ne $v) { W ('{0,-28} {1,12}  0x{1:X8}' -f $n, $v) } else { W ('{0,-28} (absent)' -f $n) }
  }
}

W ('mode={0} variant={1} target={2} width={3} fast={4} user={5} {6}' -f $Mode, $Variant, $Target, $Width, [bool]$Fast, [Environment]::UserName, [Ccd]::Session())
switch ($Mode) {
  'dump' {
    W ([Ccd]::Dump())
    W ((Get-Service DispBrokerDesktopSvc,DisplayEnhancementService,DeviceInstall,DsmSvc,PlugPlay -ErrorAction SilentlyContinue |
        Format-Table Name,Status,StartType -AutoSize | Out-String -Width 200))
    W ((Get-PnpDevice -Class Monitor -ErrorAction SilentlyContinue |
        Format-Table Status,ConfigManagerErrorCode,Present,FriendlyName,InstanceId -AutoSize | Out-String -Width 300))
    W ((Get-CimInstance -Namespace root\wmi -ClassName WmiMonitorConnectionParams -ErrorAction SilentlyContinue |
        Format-Table InstanceName,VideoOutputTechnology,Active -AutoSize | Out-String -Width 300))
    W ((reg.exe query 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\Configuration' /s 2>&1) | Out-String)
    W ((reg.exe query 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\Connectivity' /s 2>&1) | Out-String)
    Traces 'dump'
  }
  'validate' {
    Traces 'before'
    W ([Ccd]::TopologyProbe())
    foreach ($v in 1,2,3,4) {
      $sb = New-Object System.Text.StringBuilder
      [void][Ccd]::Submit($v, [uint32]$Target, [uint32]$Width, $false, $sb)
      W $sb.ToString()
    }
    Start-Sleep -Seconds 2
    Traces 'after-validate'
  }
  'apply' {
    if (-not [Ccd]::InConsole()) { W 'ABORT: not running in the active console session'; break }
    $save = Join-Path $Dir 'active-before-apply.bin'
    $keep = Join-Path $Dir 'keep'
    Remove-Item $keep -ErrorAction SilentlyContinue
    $saveRc = [Ccd]::Save($save)
    if (-not $Fast) {
      W ('save active config rc=' + $saveRc)
      Traces 'before'
    }
    $sb = New-Object System.Text.StringBuilder
    $rc = [Ccd]::Submit($Variant, [uint32]$Target, [uint32]$Width, $true, $sb)
    if ($Fast) {
      # The watcher creates keep right after the saved-config timestamp changes;
      # skip the large trace/dump and the 3 s settle wait for a much quicker switch.
      W ($sb.ToString())
      Start-Sleep -Milliseconds 200
    } else {
      W $sb.ToString()
      Start-Sleep -Seconds 3
      Traces 'after-apply+3s'
      W ([Ccd]::Dump())
    }
    if ($rc -eq 0) {
      if ($Fast) {
        # Watch for keep every 100 ms so the watcher's quick switch is not held
        # up by a full-second sleep.
        $limit = $KeepSeconds * 10
        for ($i = 0; $i -lt $limit -and -not (Test-Path $keep); $i++) { Start-Sleep -Milliseconds 100 }
      } else {
        for ($i = 0; $i -lt $KeepSeconds -and -not (Test-Path $keep); $i++) { Start-Sleep -Seconds 1 }
      }
    }
    if (Test-Path $keep) { W 'KEEP file found: external-only stays active (NOT saved to the CCD database)' }
    else {
      $sb2 = New-Object System.Text.StringBuilder
      [void][Ccd]::Revert($save, $sb2)
      W $sb2.ToString()
      if (-not $Fast) {
        Start-Sleep -Seconds 2
        Traces 'after-revert'
      }
    }
  }
  'revert' {
    $sb = New-Object System.Text.StringBuilder
    [void][Ccd]::Revert((Join-Path $Dir 'active-before-apply.bin'), $sb)
    W $sb.ToString()
  }
}
