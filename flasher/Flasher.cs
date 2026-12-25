using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Management;
using System.Security.Principal;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace SwitchWOA
{
    public class DiskInfo
    {
        public int Index;
        public string Model;
        public long Size;
        public string Interface;
        public string MediaType;
        public override string ToString()
        {
            double gb = Size / 1073741824.0;
            return string.Format("Disk {0}  {1}  {2:0.0} GB  [{3}{4}]", Index, Model, gb, Interface,
                string.IsNullOrEmpty(MediaType) ? "" : ", " + MediaType);
        }
    }

    public class PartitionInfo
    {
        public int DiskIndex;
        public int PartitionNumber;
        public string Letter;
        public string FileSystem;
        public string Label;
        public long Size;
        public string Type;
        public override string ToString()
        {
            double gb = Size / 1073741824.0;
            string l = string.IsNullOrEmpty(Letter) ? "无盘符" : (Letter + ":");
            return string.Format("分区 {0}  {1}  {2}  {3:0.0} GB  {4}  {5}", PartitionNumber, l,
                string.IsNullOrEmpty(FileSystem) ? "?" : FileSystem, gb,
                string.IsNullOrEmpty(Label) ? "" : Label, Type);
        }
    }

    public class WimImage
    {
        public int Index;
        public string Name;
        public override string ToString() { return Index + ": " + Name; }
    }

    public static class FlasherCore
    {
        public static string BaseDir = AppDomain.CurrentDomain.BaseDirectory;
        public static string PayloadDir { get { return Path.Combine(BaseDir, "payload"); } }
        public static string DefaultImage
        {
            get
            {
                string iso = Path.Combine(PayloadDir, "windows", "Windows11-arm64.iso");
                return File.Exists(iso) ? iso : Path.Combine(PayloadDir, "windows", "install.wim");
            }
        }
        public static string LogFile = Path.Combine(BaseDir, "flasher.log");
        public static Action<string> Sink;

        public static void InitLog(string file)
        {
            LogFile = file;
            try { File.WriteAllText(LogFile, "=== SwitchWOA Flasher " + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss") + " ===\r\n", Encoding.UTF8); } catch { }
        }

        public static void Log(string msg)
        {
            string line = "[" + DateTime.Now.ToString("HH:mm:ss") + "] " + msg;
            try { File.AppendAllText(LogFile, line + "\r\n", Encoding.UTF8); } catch { }
            Action<string> s = Sink;
            if (s != null) { try { s(line); } catch { } }
            try { Console.WriteLine(line); } catch { }
        }

        public static bool IsAdmin()
        {
            try
            {
                using (WindowsIdentity id = WindowsIdentity.GetCurrent())
                    return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
            }
            catch { return false; }
        }

        // includeFixed=false -> only memory cards (Removable Media); true -> all disks (CLI/VHD testing).
        public static List<DiskInfo> ListDisks(bool includeFixed)
        {
            HashSet<int> system = new HashSet<int>();
            try
            {
                using (ManagementObjectSearcher s = new ManagementObjectSearcher("SELECT * FROM Win32_LogicalDisk WHERE DeviceID='C:'"))
                {
                    foreach (ManagementObject ld in s.Get())
                    {
                        foreach (ManagementObject part in ld.GetRelated("Win32_DiskPartition"))
                        {
                            foreach (ManagementObject drv in part.GetRelated("Win32_DiskDrive"))
                            {
                                try { system.Add(Convert.ToInt32(drv["Index"])); } catch { }
                            }
                        }
                    }
                }
            }
            catch { }
            List<DiskInfo> outList = new List<DiskInfo>();
            using (ManagementObjectSearcher s = new ManagementObjectSearcher("SELECT * FROM Win32_DiskDrive"))
            {
                foreach (ManagementObject d in s.Get())
                {
                    DiskInfo di = new DiskInfo();
                    try { di.Index = Convert.ToInt32(d["Index"]); } catch { continue; }
                    di.Model = Convert.ToString(d["Model"]);
                    di.Interface = Convert.ToString(d["InterfaceType"]);
                    di.MediaType = Convert.ToString(d["MediaType"]);
                    try { di.Size = Convert.ToInt64(d["Size"]); } catch { di.Size = 0; }
                    if (system.Contains(di.Index)) continue;
                    bool removable = (di.MediaType ?? "").IndexOf("Removable", StringComparison.OrdinalIgnoreCase) >= 0;
                    if (!includeFixed && !removable) continue;
                    if (di.Size <= 0) continue;
                    outList.Add(di);
                }
            }
            outList.Sort(delegate(DiskInfo a, DiskInfo b) { return a.Index.CompareTo(b.Index); });
            return outList;
        }

        public static List<PartitionInfo> ListPartitions(int diskIndex)
        {
            List<PartitionInfo> list = new List<PartitionInfo>();
            using (ManagementObjectSearcher s = new ManagementObjectSearcher("SELECT * FROM Win32_DiskPartition WHERE DiskIndex=" + diskIndex))
            {
                foreach (ManagementObject p in s.Get())
                {
                    PartitionInfo pi = new PartitionInfo();
                    pi.DiskIndex = diskIndex;
                    try { pi.PartitionNumber = Convert.ToInt32(p["Index"]) + 1; } catch { pi.PartitionNumber = 1; }
                    try { pi.Size = Convert.ToInt64(p["Size"]); } catch { pi.Size = 0; }
                    pi.Type = Convert.ToString(p["Type"]);
                    pi.FileSystem = "";
                    pi.Label = "";
                    try
                    {
                        foreach (ManagementObject ld in p.GetRelated("Win32_LogicalDisk"))
                        {
                            string did = Convert.ToString(ld["DeviceID"]);
                            if (!string.IsNullOrEmpty(did)) { pi.Letter = did.Substring(0, 1); pi.FileSystem = Convert.ToString(ld["FileSystem"]); pi.Label = Convert.ToString(ld["VolumeName"]); }
                            break;
                        }
                    }
                    catch { }
                    list.Add(pi);
                }
            }
            list.Sort(delegate(PartitionInfo a, PartitionInfo b) { return a.PartitionNumber.CompareTo(b.PartitionNumber); });
            return list;
        }

        public static List<WimImage> ListWimImages(string path)
        {
            List<WimImage> list = new List<WimImage>();
            try
            {
                string unattend;
                path = ResolveImage(path, out unattend);
                string wimlib = Path.Combine(PayloadDir, "tools", "wimlib-imagex.exe");
                ProcessStartInfo psi = new ProcessStartInfo(wimlib, "info \"" + path + "\"");
                psi.UseShellExecute = false; psi.CreateNoWindow = true; psi.RedirectStandardOutput = true; psi.RedirectStandardError = true;
                using (Process p = Process.Start(psi))
                {
                    string txt = p.StandardOutput.ReadToEnd() + p.StandardError.ReadToEnd();
                    p.WaitForExit();
                    WimImage cur = null;
                    foreach (string raw in txt.Split(new char[] { '\r', '\n' }))
                    {
                        string line = raw.Trim();
                        if (line.StartsWith("Index:"))
                        {
                            int idx;
                            if (int.TryParse(line.Substring(6).Trim(), out idx)) { cur = new WimImage(); cur.Index = idx; cur.Name = ""; list.Add(cur); }
                        }
                        else if (line.StartsWith("Name:") && cur != null && string.IsNullOrEmpty(cur.Name))
                        {
                            cur.Name = line.Substring(5).Trim();
                        }
                    }
                }
            }
            catch { }
            return list;
        }

        public static string[] ChooseLetters(int count)
        {
            HashSet<char> used = new HashSet<char>();
            try { foreach (DriveInfo d in DriveInfo.GetDrives()) if (d.Name.Length > 0) used.Add(char.ToUpper(d.Name[0])); } catch { }
            char[] cand = "WXYZVUTSRQPONMLKJIHGFED".ToCharArray();
            List<char> got = new List<char>();
            foreach (char c in cand) { if (!used.Contains(c)) { got.Add(c); if (got.Count == count) break; } }
            if (got.Count < count) throw new Exception("No free drive letters");
            return got.Select(delegate(char c) { return c.ToString(); }).ToArray();
        }

        public static bool WaitDrive(string letter, int seconds)
        {
            for (int i = 0; i < seconds * 2; i++)
            {
                try { if (Directory.Exists(letter + ":\\")) return true; } catch { }
                System.Threading.Thread.Sleep(500);
            }
            return false;
        }

        public static int RunCmd(string command)
        {
            Log("> " + command);
            ProcessStartInfo psi = new ProcessStartInfo("cmd.exe", "/c " + command);
            psi.UseShellExecute = false; psi.CreateNoWindow = true; psi.WindowStyle = ProcessWindowStyle.Hidden;
            using (Process p = Process.Start(psi))
            {
                p.WaitForExit();
                Log("  exit=" + p.ExitCode);
                return p.ExitCode;
            }
        }

        public static int RunExe(string exe, string args, string workDir)
        {
            Log("> \"" + exe + "\" " + args);
            ProcessStartInfo psi = new ProcessStartInfo(exe, args);
            psi.UseShellExecute = false; psi.CreateNoWindow = true; psi.WindowStyle = ProcessWindowStyle.Hidden;
            psi.RedirectStandardOutput = true; psi.RedirectStandardError = true;
            if (!string.IsNullOrEmpty(workDir)) psi.WorkingDirectory = workDir;
            using (Process p = Process.Start(psi))
            {
                Task<string> o = p.StandardOutput.ReadToEndAsync();
                Task<string> e = p.StandardError.ReadToEndAsync();
                p.WaitForExit();
                string txt = o.Result + e.Result;
                if (txt.Length > 0)
                {
                    foreach (string line in txt.Split(new char[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
                        if (line.Length > 0) { try { File.AppendAllText(LogFile, "    " + line + "\r\n", Encoding.UTF8); } catch { } }
                }
                Log("  exit=" + p.ExitCode);
                return p.ExitCode;
            }
        }

        public static string RunCapture(string exe, string args)
        {
            try
            {
                ProcessStartInfo psi = new ProcessStartInfo(exe, args);
                psi.UseShellExecute = false; psi.CreateNoWindow = true; psi.WindowStyle = ProcessWindowStyle.Hidden;
                psi.RedirectStandardOutput = true; psi.RedirectStandardError = true;
                using (Process p = Process.Start(psi))
                {
                    string o = p.StandardOutput.ReadToEnd();
                    string e = p.StandardError.ReadToEnd();
                    p.WaitForExit();
                    return (o + "\n" + e).Trim();
                }
            }
            catch { return ""; }
        }

        public static string EnsureIsoMounted(string isoPath)
        {
            string esc = isoPath.Replace("'", "''");
            string ps = "$p='" + esc + "'; $i=Get-DiskImage -ImagePath $p -ErrorAction SilentlyContinue; if(-not $i -or -not $i.Attached){ Mount-DiskImage -ImagePath $p -ErrorAction SilentlyContinue | Out-Null; Start-Sleep -Milliseconds 1500 }; $v=Get-DiskImage -ImagePath $p -ErrorAction SilentlyContinue | Get-Volume -ErrorAction SilentlyContinue | Where-Object { $_.DriveLetter } | Select-Object -First 1; if($v){ $v.DriveLetter }";
            string outTxt = RunCapture("powershell.exe", "-NoProfile -Command \"" + ps + "\"");
            foreach (string raw in outTxt.Split(new char[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
            {
                string line = raw.Trim();
                if (line.Length == 1 && char.IsLetter(line[0])) return line;
            }
            throw new Exception("无法挂载/读取 ISO：" + isoPath);
        }

        // Returns the actual WIM/ESD path (mounting an ISO if needed) and an optional autounattend.xml.
        public static string ResolveImage(string source, out string unattendPath)
        {
            unattendPath = null;
            if (string.IsNullOrEmpty(source)) source = DefaultImage;
            if (source.EndsWith(".iso", StringComparison.OrdinalIgnoreCase))
            {
                string letter = EnsureIsoMounted(source);
                string root = letter + ":\\";
                string[] cands = new string[] { "sources\\install.wim", "sources\\install.esd", "sources\\install.swm" };
                string actual = null;
                foreach (string c in cands) { string p = Path.Combine(root, c); if (File.Exists(p)) { actual = p; break; } }
                if (actual == null) throw new Exception("ISO 内未找到 sources\\install.wim / install.esd：" + source);
                string u = Path.Combine(root, "autounattend.xml");
                if (File.Exists(u)) unattendPath = u;
                Log("ISO mounted: " + letter + ": -> " + actual + (unattendPath != null ? " (autounattend.xml)" : ""));
                return actual;
            }
            string dir = Path.GetDirectoryName(source);
            if (!string.IsNullOrEmpty(dir))
            {
                string u = Path.Combine(dir, "autounattend.xml");
                if (File.Exists(u)) unattendPath = u;
            }
            return source;
        }

        public static void CopyDir(string src, string dst)
        {
            Directory.CreateDirectory(dst);
            foreach (string f in Directory.GetFiles(src))
            {
                string d = Path.Combine(dst, Path.GetFileName(f));
                if (File.Exists(d))
                {
                    try { File.SetAttributes(d, FileAttributes.Normal); } catch { }
                    try { File.Delete(d); } catch { }
                }
                File.Copy(f, d, true);
            }
            foreach (string d in Directory.GetDirectories(src))
                CopyDir(d, Path.Combine(dst, Path.GetFileName(d)));
        }

        // Pick a safe default from the image metadata instead of hard-coding an index.
        // Prefer Pro (but not Enterprise); otherwise use the first available edition.
        public static int PickDefaultImageIndex(List<WimImage> images)
        {
            if (images == null || images.Count == 0) return 0;
            int pick = images.FindIndex(delegate(WimImage im) { return im.Name.IndexOf("Pro", StringComparison.OrdinalIgnoreCase) >= 0 && im.Name.IndexOf("Enterprise", StringComparison.OrdinalIgnoreCase) < 0; });
            if (pick < 0) pick = 0;
            return images[pick].Index;
        }

        public static string EnsureLetter(PartitionInfo part)
        {
            if (!string.IsNullOrEmpty(part.Letter)) return part.Letter;
            string[] free = ChooseLetters(1);
            string L = free[0];
            string script = Path.Combine(Path.GetTempPath(), "swoa-assign-" + Guid.NewGuid().ToString("N") + ".txt");
            File.WriteAllText(script, "select disk " + part.DiskIndex + "\r\nselect partition " + part.PartitionNumber + "\r\nassign letter=" + L + "\r\nexit\r\n", Encoding.ASCII);
            RunCmd("diskpart.exe /s \"" + script + "\" >> \"" + LogFile + "\" 2>&1");
            try { File.Delete(script); } catch { }
            if (WaitDrive(L, 20)) { part.Letter = L; return L; }
            throw new Exception("无法给分区 " + part.PartitionNumber + " 分配盘符");
        }

        private static bool ApplyTestMode(string bcd, bool enable)
        {
            string v = enable ? "on" : "off";
            int r1 = RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {bootmgr} testsigning " + v + " >> \"" + LogFile + "\" 2>&1");
            int r2 = RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {bootmgr} nointegritychecks " + v + " >> \"" + LogFile + "\" 2>&1");
            int r3 = RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {default} testsigning " + v + " >> \"" + LogFile + "\" 2>&1");
            int r4 = RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {default} nointegritychecks " + v + " >> \"" + LogFile + "\" 2>&1");
            string txt = RunCapture("bcdedit.exe", "/store \"" + bcd + "\" /enum {bootmgr}");
            bool ts = System.Text.RegularExpressions.Regex.IsMatch(txt, @"testsigning\s+Yes", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
            bool ni = System.Text.RegularExpressions.Regex.IsMatch(txt, @"nointegritychecks\s+Yes", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
            Log("Test mode requested=" + enable + "; BCD testsigning=" + ts + " nointegritychecks=" + ni);
            if (r1 != 0 || r2 != 0 || r3 != 0 || r4 != 0) { Log("ERROR: bcdedit test-mode command failed"); return false; }
            if (enable != ts || enable != ni) { Log("ERROR: BCD test-mode verification mismatch"); return false; }
            return true;
        }

        private static Version InfVersion(string dir)
        {
            try
            {
                string inf = Directory.GetFiles(dir, "*.inf").FirstOrDefault();
                if (inf == null) return new Version(0, 0, 0, 0);
                foreach (string raw in File.ReadAllLines(inf))
                {
                    string line = raw.Trim();
                    if (line.StartsWith("DriverVer", StringComparison.OrdinalIgnoreCase))
                    {
                        int eq = line.IndexOf('=');
                        if (eq >= 0)
                        {
                            string[] parts = line.Substring(eq + 1).Split(',');
                            if (parts.Length >= 2)
                            {
                                Version v;
                                if (Version.TryParse(parts[1].Trim(), out v)) return v;
                            }
                        }
                    }
                }
            }
            catch { }
            return new Version(0, 0, 0, 0);
        }

        // Offline: trust test certs + add latest driver of each device to the image's DriverStore.
        private static bool InjectOffline(string wl, bool testMode)
        {
            try
            {
                string scripts = wl + ":\\Windows\\Setup\\Scripts";
                Directory.CreateDirectory(scripts);
                string soft = wl + ":\\Windows\\System32\\config\\SOFTWARE";
                if (File.Exists(soft))
                {
                    int c = RunExe("reg.exe", "load HKLM\\SWOA_CERT \"" + soft + "\"", null);
                    if (c == 0)
                    {
                        string cdir = Path.Combine(PayloadDir, "setup", "certreg");
                        if (Directory.Exists(cdir))
                        {
                            foreach (string reg in Directory.GetFiles(cdir, "*.reg")) RunExe("reg.exe", "import \"" + reg + "\"", null);
                        }
                        RunExe("reg.exe", "unload HKLM\\SWOA_CERT", null);
                        Log("Offline test certificates imported into image");
                    }
                    else Log("WARN: could not load offline SOFTWARE hive for cert import");
                }

                string drvRoot = Path.Combine(PayloadDir, "setup", "drivers");
                string[] order = new string[] { "tegra210i2c", "tegra210gpio", "switchbattery", "switchfan", "switchcpu", "switchrtc", "switchsensor", "switchpwrbtn", "swhid", "swrail", "switchtouch", "switchaudio", "switchbt", "switchwifi", "tegragpurender" };
                string tmp = Path.Combine(Path.GetTempPath(), "swoa-drv-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(tmp);
                int selected = 0;
                foreach (string prefix in order)
                {
                    string[] cands = Directory.GetDirectories(drvRoot, prefix + ".inf*");
                    if (cands.Length == 0) continue;
                    string best = cands[0]; Version bestV = InfVersion(best);
                    for (int i = 1; i < cands.Length; i++)
                    {
                        Version v = InfVersion(cands[i]);
                        if (v > bestV) { best = cands[i]; bestV = v; }
                    }
                    CopyDir(best, Path.Combine(tmp, Path.GetFileName(best)));
                    selected++;
                    Log("offline driver " + prefix + " -> " + Path.GetFileName(best) + " v" + bestV);
                }
                if (selected == 0) { Log("WARN: no offline drivers selected"); return false; }

                string dism = Path.Combine(Environment.SystemDirectory, "dism.exe");
                string dlog = Path.Combine(BaseDir, "dism-drivers.log");
                int rc = RunExe(dism, "/Image:" + wl + ":\\ /Add-Driver /Driver:\"" + tmp + "\" /Recurse /ForceUnsigned /LogPath:\"" + dlog + "\"", null);
                Log("DISM offline driver injection exit=" + rc);
                try { Directory.Delete(tmp, true); } catch { }
                if (rc == 0)
                {
                    File.WriteAllText(Path.Combine(scripts, "drivers.offline"), "ok\r\n", Encoding.ASCII);
                    Log("Offline driver injection complete; drivers.offline marker written");
                    return true;
                }
                return false;
            }
            catch (Exception ex) { Log("WARN: offline driver injection failed: " + ex.Message); return false; }
        }

        private static bool InstallCommon(string fl, string wl, string imagePath, int imageIndex, bool skipWindows, bool testMode)
        {
            string actualImage = null, unattendPath = null;
            try { actualImage = ResolveImage(imagePath, out unattendPath); }
            catch (Exception ex) { Log("ERROR: " + ex.Message); return false; }

            // Boot payload.
            Log("Copying boot payload ...");
            CopyDir(Path.Combine(PayloadDir, "boot"), fl + ":\\");
            Log("Boot payload copied");

            // BCD.
            string bcd = fl + ":\\EFI\\Microsoft\\Boot\\BCD";
            int b1 = RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {bootmgr} device partition=" + fl + ": >> \"" + LogFile + "\" 2>&1");
            int b2 = RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {default} device partition=" + wl + ": >> \"" + LogFile + "\" 2>&1");
            int b3 = RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {default} osdevice partition=" + wl + ": >> \"" + LogFile + "\" 2>&1");
            RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {bootmgr} path \\EFI\\Microsoft\\Boot\\bootmgfw.efi >> \"" + LogFile + "\" 2>&1");
            int brc = RunCmd("bcdedit.exe /store \"" + bcd + "\" /enum {default} >> \"" + LogFile + "\" 2>&1");
            if (b1 != 0 || b2 != 0 || b3 != 0 || brc != 0) { Log("ERROR: BCD update failed"); return false; }
            Log("BCD updated");

            // Windows image.
            if (!File.Exists(actualImage)) { Log("ERROR: image not found: " + actualImage); return false; }
            if (!skipWindows)
            {
                string wimlib = Path.Combine(PayloadDir, "tools", "wimlib-imagex.exe");
                Log("Applying Windows image " + actualImage + " index " + imageIndex + " (this can take several minutes) ...");
                int wrc = RunExe(wimlib, "apply \"" + actualImage + "\" " + imageIndex + " " + wl + ":\\", Path.Combine(PayloadDir, "tools"));
                if (wrc != 0) { Log("ERROR: wimlib apply failed; exit=" + wrc); return false; }
                if (!File.Exists(wl + ":\\Windows\\System32\\winload.efi")) { Log("ERROR: Windows image apply did not produce winload.efi"); return false; }
                Log("Windows image applied");

                if (!string.IsNullOrEmpty(unattendPath) && File.Exists(unattendPath))
                {
                    Directory.CreateDirectory(wl + ":\\Windows\\Panther");
                    File.Copy(unattendPath, wl + ":\\Windows\\Panther\\unattend.xml", true);
                    Directory.CreateDirectory(wl + ":\\Windows\\System32\\Sysprep");
                    File.Copy(unattendPath, wl + ":\\Windows\\System32\\Sysprep\\unattend.xml", true);
                    Log("autounattend.xml copied to Windows\\Panther and Sysprep (skip OOBE / auto-logon)");
                }
                // Offline trust certs + inject latest drivers so first boot has touch/USB/storage drivers ready.
                if (!InjectOffline(wl, testMode)) Log("WARN: offline driver injection failed; setup-drivers will install drivers at first logon");
            }
            else Log("SKIP Windows image apply (test mode)");

            // Test signing: default on after image deployment (testsigning + nointegritychecks).
            if (!ApplyTestMode(fl + ":\\EFI\\Microsoft\\Boot\\BCD", testMode)) return false;
            try
            {
                string scriptDir = wl + ":\\Windows\\Setup\\Scripts";
                Directory.CreateDirectory(scriptDir);
                string marker = Path.Combine(scriptDir, testMode ? "testmode.on" : "testmode.off");
                File.WriteAllText(marker, testMode ? "on\r\n" : "off\r\n", Encoding.ASCII);
            }
            catch (Exception ex) { Log("WARN: could not write test-mode marker: " + ex.Message); }

            // Driver/setup payload.
            string setupDst = wl + ":\\Windows\\Setup\\Scripts";
            CopyDir(Path.Combine(PayloadDir, "setup"), setupDst);
            File.Copy(Path.Combine(PayloadDir, "setup", "SetupComplete.cmd"), Path.Combine(setupDst, "SetupComplete.cmd"), true);
            Directory.CreateDirectory(wl + ":\\SwitchWOA");
            File.WriteAllText(wl + ":\\SwitchWOA\\README.txt",
                "Switch OLED Windows 11 ARM64\r\n" +
                "Drivers, UEFI and test certificates are installed automatically by C:\\Windows\\Setup\\Scripts\\setup-drivers.ps1 during first boot.\r\n" +
                "Log: C:\\Windows\\Setup\\Scripts\\install.log\r\n" +
                "After first logon, reboot once so the GPU driver can start.\r\n", Encoding.UTF8);
            Log("Driver setup payload copied");

            // Guarantee driver installation at first logon even if unattend skips SetupComplete.cmd.
            if (!skipWindows)
            {
                string soft = wl + ":\\Windows\\System32\\config\\SOFTWARE";
                if (File.Exists(soft))
                {
                    int l1 = RunExe("reg.exe", "load HKLM\\SWOA_FLASH_SW \"" + soft + "\"", null);
                    if (l1 == 0)
                    {
                        string cmd = "powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File C:\\Windows\\Setup\\Scripts\\setup-drivers.ps1";
                        RunExe("reg.exe", "add HKLM\\SWOA_FLASH_SW\\Microsoft\\Windows\\CurrentVersion\\RunOnce /v SwitchWOADrivers /t REG_SZ /d \"" + cmd + "\" /f", null);
                        string appxCmd = "powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File C:\\Windows\\Setup\\Scripts\\register-appx.ps1";
                        RunExe("reg.exe", "add HKLM\\SWOA_FLASH_SW\\Microsoft\\Windows\\CurrentVersion\\RunOnce /v SwitchWOAAppx /t REG_SZ /d \"" + appxCmd + "\" /f", null);
                        RunExe("reg.exe", "unload HKLM\\SWOA_FLASH_SW", null);
                        Log("RunOnce driver setup + Appx registration registered; AutoAdminLogon is set later by SwitchWOAFirstBoot service");
                    }
                    else Log("WARN: could not load offline SOFTWARE hive; relying on SetupComplete.cmd");
                }
                // One-shot SYSTEM service: enables Administrator + auto-logon after Windows initializes SAM.
                string sys = wl + ":\\Windows\\System32\\config\\SYSTEM";
                if (File.Exists(sys))
                {
                    int s1 = RunExe("reg.exe", "load HKLM\\SWOA_FLASH_SYS \"" + sys + "\"", null);
                    if (s1 == 0)
                    {
                        string svc = "HKLM\\SWOA_FLASH_SYS\\ControlSet001\\Services\\SwitchWOAFirstBoot";
                        RunExe("reg.exe", "add " + svc + " /v ImagePath /t REG_EXPAND_SZ /d \"C:\\Windows\\Setup\\Scripts\\SwitchWOAFirstBoot.exe\" /f", null);
                        RunExe("reg.exe", "add " + svc + " /v Type /t REG_DWORD /d 16 /f", null);
                        RunExe("reg.exe", "add " + svc + " /v Start /t REG_DWORD /d 2 /f", null);
                        RunExe("reg.exe", "add " + svc + " /v ErrorControl /t REG_DWORD /d 1 /f", null);
                        RunExe("reg.exe", "add " + svc + " /v ObjectName /t REG_SZ /d LocalSystem /f", null);
                        RunExe("reg.exe", "unload HKLM\\SWOA_FLASH_SYS", null);
                        Log("First-boot service SwitchWOAFirstBoot registered (enables Administrator/auto-logon on first boot)");
                    }
                    else Log("WARN: could not load offline SYSTEM hive; first-boot account service not registered");
                }
            }
            return true;
        }

        // Fresh flash: wipe disk, MBR SWOA, FAT32 + NTFS, format via fat32format, install.
        private static string XmlEsc(string s) { return s.Replace("&", "&amp;").Replace("<", "&lt;").Replace(">", "&gt;").Replace("\"", "&quot;"); }

        // ISO path: stage the ISO's own Windows Setup (boot.wim + autounattend.xml) instead of applying install.esd directly.
        private static bool StageIsoSetup(string fl, string wl, string isoSource, bool testMode, bool skipWindows)
        {
            try
            {
                string unattendPath;
                string actual = ResolveImage(isoSource, out unattendPath);
                string sourcesDir = Path.GetDirectoryName(actual);
                string root = Directory.GetParent(sourcesDir).FullName;
                string bootWim = Path.Combine(root, "sources", "boot.wim");
                if (!File.Exists(bootWim)) { Log("ERROR: ISO boot.wim not found: " + bootWim); return false; }
                string isoUnattend = Path.Combine(root, "autounattend.xml");
                if (!File.Exists(isoUnattend)) { Log("ERROR: ISO autounattend.xml not found"); return false; }

                Log("Staging ISO Windows Setup to " + fl + ": ...");
                CopyDir(Path.Combine(PayloadDir, "boot"), fl + ":\\");
                if (Directory.Exists(Path.Combine(root, "efi"))) CopyDir(Path.Combine(root, "efi"), fl + ":\\EFI");
                if (Directory.Exists(Path.Combine(root, "boot"))) CopyDir(Path.Combine(root, "boot"), fl + ":\\boot");
                if (File.Exists(Path.Combine(root, "bootmgr.efi"))) File.Copy(Path.Combine(root, "bootmgr.efi"), fl + ":\\bootmgr.efi", true);

                string dstSources = fl + ":\\sources";
                Directory.CreateDirectory(dstSources);
                File.Copy(bootWim, Path.Combine(dstSources, "boot.wim"), true);
                string installName = Path.GetFileName(actual);
                File.Copy(actual, Path.Combine(dstSources, installName), true);
                Log("Copied boot.wim and " + installName);

                // $OEM$ payload: copied to Windows\Setup\Scripts during Setup.
                string oemScripts = fl + ":\\$OEM$\\$$\\Setup\\Scripts";
                CopyDir(Path.Combine(PayloadDir, "setup"), oemScripts);
                File.WriteAllText(Path.Combine(oemScripts, testMode ? "testmode.on" : "testmode.off"), testMode ? "on\r\n" : "off\r\n", Encoding.ASCII);

                // Modify the ISO's autounattend: install to disk 0 partition 2, test signing in specialize,
                // and first-logon commands for drivers + Appx (OOBE is skipped by the ISO's own settings).
                string xml = File.ReadAllText(isoUnattend, Encoding.UTF8);
                if (xml.IndexOf("</OSImage>") < 0 || xml.IndexOf("</FirstLogonCommands>") < 0 || xml.IndexOf("</unattend>") < 0)
                { Log("ERROR: unexpected autounattend.xml layout"); return false; }
                xml = xml.Replace("</OSImage>", "<InstallTo><DiskID>0</DiskID><PartitionID>2</PartitionID></InstallTo></OSImage>");
                string firstLogon =
                    "<SynchronousCommand wcm:action=\"add\"><Order>2</Order><CommandLine>powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File C:\\Windows\\Setup\\Scripts\\setup-drivers.ps1</CommandLine></SynchronousCommand>" +
                    "<SynchronousCommand wcm:action=\"add\"><Order>3</Order><CommandLine>powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File C:\\Windows\\Setup\\Scripts\\register-appx.ps1</CommandLine></SynchronousCommand>";
                xml = xml.Replace("</FirstLogonCommands>", firstLogon + "</FirstLogonCommands>");
                string v = testMode ? "on" : "off";
                string bcdCmd = "cmd /c bcdedit /set {bootmgr} testsigning " + v + " &amp; bcdedit /set {default} testsigning " + v + " &amp; bcdedit /set {bootmgr} nointegritychecks " + v + " &amp; bcdedit /set {default} nointegritychecks " + v;
                string specialize =
                    "<settings pass=\"specialize\"><component name=\"Microsoft-Windows-Deployment\" processorArchitecture=\"arm64\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\" xmlns:wcm=\"http://schemas.microsoft.com/WMIConfig/2002/State\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">" +
                    "<RunSynchronous><RunSynchronousCommand wcm:action=\"add\"><Order>1</Order><Path>" + bcdCmd + "</Path></RunSynchronousCommand></RunSynchronous></component></settings>";
                xml = xml.Replace("</unattend>", specialize + "</unattend>");
                File.WriteAllText(fl + ":\\autounattend.xml", xml, new UTF8Encoding(false));
                Log("autounattend.xml patched (InstallTo disk0/part2, test signing, first-logon commands)");

                Log("ISO Windows Setup staged. Boot the Switch; Windows Setup will install automatically, then first logon runs drivers/Appx.");
                Log("DONE: ISO setup staging complete (testMode=" + testMode + ", winPart=" + wl + ").");
                return true;
            }
            catch (Exception ex) { Log("ERROR: ISO setup staging failed: " + ex.ToString()); return false; }
        }

        public static bool Flash(int diskIndex, int winGB, bool allowFixed, string imagePath, int imageIndex, bool skipWindows, bool testMode, bool manualIso)
        {
            try
            {
                if (!IsAdmin()) { Log("ERROR: administrator privileges required"); return false; }
                List<DiskInfo> disks = ListDisks(allowFixed);
                DiskInfo disk = disks.FirstOrDefault(delegate(DiskInfo d) { return d.Index == diskIndex; });
                if (disk == null) { Log("ERROR: disk " + diskIndex + " not found (not a memory card unless --allow-fixed)"); return false; }
                if (string.IsNullOrEmpty(imagePath)) imagePath = DefaultImage;
                long totalMB = disk.Size / 1048576L;
                long winMB = (long)winGB * 1024L;
                long fatMB = totalMB - winMB - 2;
                if (winGB < 32) { Log("ERROR: Windows size too small (min 32 GB)"); return false; }
                if (fatMB < 32768) { Log("ERROR: FAT32 partition would be < 32 GB (reduce Windows size)"); return false; }
                string[] letters = ChooseLetters(2);
                string fl = letters[0], wl = letters[1];
                Log(string.Format("Target: disk {0} {1} {2:0.0} GB; Windows={3} GB; FAT32={4} GB; FAT32={5}: Windows={6}:",
                    disk.Index, disk.Model, disk.Size / 1073741824.0, winGB, fatMB / 1024.0, fl, wl));

                string tmp = Path.Combine(Path.GetTempPath(), "swoa-flash-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(tmp);
                string script = Path.Combine(tmp, "part.txt");
                string[] lines = new string[] {
                    "select disk " + diskIndex, "clean", "convert mbr", "uniqueid disk id=53574F41",
                    "create partition primary size=" + fatMB, "active", "assign letter=" + fl,
                    "create partition primary size=" + winMB, "assign letter=" + wl,
                    "format fs=ntfs quick label=Windows", "rescan", "exit"
                };
                File.WriteAllText(script, string.Join("\r\n", lines) + "\r\n", Encoding.ASCII);
                int rc = RunCmd("diskpart.exe /s \"" + script + "\" >> \"" + LogFile + "\" 2>&1");
                if (rc != 0) { Log("ERROR: diskpart failed"); return false; }
                if (!WaitDrive(wl, 20)) { Log("ERROR: Windows volume " + wl + ": did not appear"); return false; }
                Log("Partitions created");

                string fat32 = Path.Combine(PayloadDir, "tools", "fat32format.exe");
                WaitDrive(fl, 15);
                int frc = RunCmd("(echo y| \"" + fat32 + "\" -c128 " + fl + ":) >> \"" + LogFile + "\" 2>&1");
                if (!WaitDrive(fl, 30)) { Log("ERROR: FAT32 format failed; exit=" + frc); return false; }
                RunCmd("label " + fl + ": SWITCH SD >> \"" + LogFile + "\" 2>&1");
                Log("FAT32 formatted");

                bool isoSetup = imagePath.EndsWith(".iso", StringComparison.OrdinalIgnoreCase) && !skipWindows && !manualIso;
                bool ok;
                if (isoSetup) ok = StageIsoSetup(fl, wl, imagePath, testMode, skipWindows);
                else ok = InstallCommon(fl, wl, imagePath, imageIndex, skipWindows, testMode);
                try { Directory.Delete(tmp, true); } catch { }
                if (ok) Log(isoSetup ? "DONE: fresh ISO Windows Setup staged. Boot the Switch to run Windows Setup." : "DONE: fresh flash complete. Reboot the Switch and boot Windows.");
                return ok;
            }
            catch (Exception ex) { Log("ERROR: " + ex.ToString()); return false; }
        }

        // Existing partitions: keep partition table, format only Windows partition, copy boot files, install.
        public static bool FlashExisting(int diskIndex, PartitionInfo bootPart, PartitionInfo winPart, bool allowFixed, string imagePath, int imageIndex, bool skipWindows, bool testMode, bool manualIso)
        {
            try
            {
                if (!IsAdmin()) { Log("ERROR: administrator privileges required"); return false; }
                if (bootPart == null || winPart == null) { Log("ERROR: boot/Windows partition not selected"); return false; }
                if (bootPart.DiskIndex != diskIndex || winPart.DiskIndex != diskIndex) { Log("ERROR: partition disk mismatch"); return false; }
                if (bootPart.PartitionNumber == winPart.PartitionNumber) { Log("ERROR: boot and Windows partitions must differ"); return false; }
                if (string.IsNullOrEmpty(imagePath)) imagePath = DefaultImage;
                string fl = EnsureLetter(bootPart);
                string wl = EnsureLetter(winPart);
                if (fl == "C" || wl == "C") { Log("ERROR: refusing to touch system partition C:"); return false; }
                if (fl == wl) { Log("ERROR: boot and Windows letters collide"); return false; }
                Log(string.Format("Existing partitions: boot={0}: (part {1}), Windows={2}: (part {3}); no repartition.", fl, bootPart.PartitionNumber, wl, winPart.PartitionNumber));

                bool isoSetup = imagePath.EndsWith(".iso", StringComparison.OrdinalIgnoreCase) && !skipWindows && !manualIso;
                if (isoSetup)
                {
                    Log("ISO setup mode: Windows Setup will format/install to " + wl + ":; no pre-format.");
                    bool okIso = StageIsoSetup(fl, wl, imagePath, testMode, skipWindows);
                    if (okIso) Log("DONE: existing-partition ISO Windows Setup staged. Boot the Switch to run Windows Setup.");
                    return okIso;
                }

                // Only the Windows partition is formatted; the FAT32/boot partition keeps its contents.
                int frc = RunCmd("format " + wl + ": /FS:NTFS /Q /Y /V:Windows >> \"" + LogFile + "\" 2>&1");
                if (frc != 0) { Log("ERROR: formatting Windows partition failed; exit=" + frc); return false; }
                Log("Windows partition formatted: " + wl + ":");

                bool ok = InstallCommon(fl, wl, imagePath, imageIndex, skipWindows, testMode);
                if (ok) Log("DONE: existing-partition flash complete. Reboot the Switch and boot Windows.");
                return ok;
            }
            catch (Exception ex) { Log("ERROR: " + ex.ToString()); return false; }
        }

        public static int RunCli(string[] args, out int exitCode)
        {
            int disk = -1, gb = 256, imgIndex = 0;
            bool allowFixed = false, yes = false, skipWindows = false, existing = false, testMode = true, manualIso = true;
            bool imageIndexSet = false;
            string image = null, bootLetter = null, winLetter = null;
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i] == "--disk" && i + 1 < args.Length) disk = int.Parse(args[++i]);
                else if (args[i] == "--win-gb" && i + 1 < args.Length) gb = int.Parse(args[++i]);
                else if (args[i] == "--image" && i + 1 < args.Length) image = args[++i];
                else if (args[i] == "--image-index" && i + 1 < args.Length) { imgIndex = int.Parse(args[++i]); imageIndexSet = true; }
                else if (args[i] == "--boot-letter" && i + 1 < args.Length) bootLetter = args[++i];
                else if (args[i] == "--win-letter" && i + 1 < args.Length) winLetter = args[++i];
                else if (args[i] == "--allow-fixed") allowFixed = true;
                else if (args[i] == "--skip-windows") skipWindows = true;
                else if (args[i] == "--existing") existing = true;
                else if (args[i] == "--no-test-mode") testMode = false;
                else if (args[i] == "--test-mode") testMode = true;
                else if (args[i] == "--manual") manualIso = true;
                else if (args[i] == "--iso-setup") manualIso = false;
                else if (args[i] == "--yes") yes = true;
            }
            if (disk < 0) { exitCode = 2; return 0; }
            if (!yes) { exitCode = 2; return 0; }
            InitLog(Path.Combine(BaseDir, "flasher-cli.log"));
            if (!skipWindows && !imageIndexSet)
            {
                // Do not assume index 2: the bundled single-edition ISO has only index 1.
                // Probe the selected image and prefer its Pro (non-Enterprise) edition,
                // matching what the GUI already does. Explicit --image-index still wins.
                List<WimImage> images = ListWimImages(image);
                if (images.Count == 0)
                {
                    Log("ERROR: could not read image editions; pass --image-index explicitly");
                    exitCode = 2;
                    return 0;
                }
                imgIndex = PickDefaultImageIndex(images);
                WimImage selected = images.FirstOrDefault(delegate(WimImage im) { return im.Index == imgIndex; });
                Log("Image index auto-detected: " + imgIndex + (selected != null ? " (" + selected.Name + ")" : ""));
            }
            bool ok;
            if (existing)
            {
                if (string.IsNullOrEmpty(bootLetter) || string.IsNullOrEmpty(winLetter)) { Log("ERROR: --existing requires --boot-letter and --win-letter"); exitCode = 2; return 0; }
                List<PartitionInfo> parts = ListPartitions(disk);
                PartitionInfo bp = parts.FirstOrDefault(delegate(PartitionInfo p) { return string.Equals(p.Letter, bootLetter, StringComparison.OrdinalIgnoreCase); });
                PartitionInfo wp = parts.FirstOrDefault(delegate(PartitionInfo p) { return string.Equals(p.Letter, winLetter, StringComparison.OrdinalIgnoreCase); });
                if (bp == null || wp == null) { Log("ERROR: selected partition letter not found on disk " + disk); exitCode = 2; return 0; }
                ok = FlashExisting(disk, bp, wp, allowFixed, image, imgIndex, skipWindows, testMode, manualIso);
            }
            else ok = Flash(disk, gb, allowFixed, image, imgIndex, skipWindows, testMode, manualIso);
            exitCode = ok ? 0 : 1;
            return 0;
        }
    }

    public class FlasherForm : Form
    {
        private ComboBox diskBox, modeBox, bootPartBox, winPartBox, imageIndexBox;
        private NumericUpDown winGb;
        private Label info, warn, status, imagePathLabel;
        private CheckBox confirm, testModeBox;
        private Button startBtn, refreshBtn, chooseImageBtn;
        private ProgressBar bar;
        private TextBox logBox;
        private List<DiskInfo> disks;
        private string imagePath;

        private const string ModeFresh = "全新刷机（清空整卡并重新分区）";
        private const string ModeExisting = "使用现有分区（不重新分区）";

        public FlasherForm()
        {
            Text = "Switch OLED · Windows 11 ARM64 一键刷机";
            ClientSize = new Size(740, 690);
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            Font = new Font("Segoe UI", 9f);
            BackColor = Color.White;

            Label title = new Label();
            title.Text = "Nintendo Switch OLED  ·  Windows 11 ARM64 一键刷机";
            title.Font = new Font("Segoe UI", 13f, FontStyle.Bold);
            title.SetBounds(20, 13, 700, 30);
            Controls.Add(title);

            Label sub = new Label();
            sub.Text = "只显示内存卡；支持全新分区，或使用已有 FAT32 启动分区 + NTFS Windows 分区；支持选择 ISO/WIM/ESD 镜像。";
            sub.ForeColor = Color.DimGray;
            sub.SetBounds(22, 43, 700, 20);
            Controls.Add(sub);

            Label lm = new Label(); lm.Text = "刷机方式："; lm.SetBounds(22, 78, 80, 22); Controls.Add(lm);
            modeBox = new ComboBox(); modeBox.DropDownStyle = ComboBoxStyle.DropDownList; modeBox.SetBounds(110, 75, 300, 26);
            modeBox.Items.Add(ModeFresh); modeBox.Items.Add(ModeExisting); modeBox.SelectedIndex = 0;
            modeBox.SelectedIndexChanged += delegate { UpdateMode(); }; Controls.Add(modeBox);

            Label l1 = new Label(); l1.Text = "目标内存卡："; l1.SetBounds(22, 112, 90, 22); Controls.Add(l1);
            diskBox = new ComboBox(); diskBox.DropDownStyle = ComboBoxStyle.DropDownList; diskBox.SetBounds(115, 109, 590, 26);
            diskBox.SelectedIndexChanged += delegate { LoadPartitions(); UpdateInfo(); UpdateStart(); }; Controls.Add(diskBox);

            Label l2 = new Label(); l2.Text = "Windows 分区 (GB)："; l2.SetBounds(22, 147, 130, 22); Controls.Add(l2);
            winGb = new NumericUpDown(); winGb.Minimum = 32; winGb.Maximum = 768; winGb.Value = 256; winGb.SetBounds(160, 144, 100, 26);
            winGb.ValueChanged += delegate { UpdateInfo(); }; Controls.Add(winGb);
            info = new Label(); info.SetBounds(280, 147, 420, 22); info.ForeColor = Color.DimGray; Controls.Add(info);

            Label lb = new Label(); lb.Text = "启动分区 (FAT32)："; lb.SetBounds(22, 180, 115, 22); Controls.Add(lb);
            bootPartBox = new ComboBox(); bootPartBox.DropDownStyle = ComboBoxStyle.DropDownList; bootPartBox.SetBounds(140, 177, 300, 26);
            bootPartBox.SelectedIndexChanged += delegate { UpdateStart(); }; Controls.Add(bootPartBox);
            Label lw = new Label(); lw.Text = "Windows 分区："; lw.SetBounds(455, 180, 90, 22); Controls.Add(lw);
            winPartBox = new ComboBox(); winPartBox.DropDownStyle = ComboBoxStyle.DropDownList; winPartBox.SetBounds(548, 177, 157, 26);
            winPartBox.SelectedIndexChanged += delegate { UpdateStart(); }; Controls.Add(winPartBox);

            warn = new Label(); warn.SetBounds(22, 213, 700, 22); warn.ForeColor = Color.Firebrick; Controls.Add(warn);

            confirm = new CheckBox(); confirm.Text = "我已确认目标卡/分区正确，并了解数据会被清空"; confirm.SetBounds(22, 242, 500, 24);
            confirm.CheckedChanged += delegate { UpdateStart(); }; Controls.Add(confirm);
            refreshBtn = new Button(); refreshBtn.Text = "刷新"; refreshBtn.SetBounds(628, 239, 80, 28); refreshBtn.Click += delegate { LoadDisks(); }; Controls.Add(refreshBtn);

            Label li = new Label(); li.Text = "Windows 镜像："; li.SetBounds(22, 276, 90, 22); Controls.Add(li);
            imagePathLabel = new Label(); imagePathLabel.SetBounds(115, 276, 360, 22); imagePathLabel.AutoEllipsis = true; imagePathLabel.ForeColor = Color.DimGray; Controls.Add(imagePathLabel);
            chooseImageBtn = new Button(); chooseImageBtn.Text = "选择镜像…"; chooseImageBtn.SetBounds(480, 273, 95, 28); chooseImageBtn.Click += delegate { ChooseImage(); }; Controls.Add(chooseImageBtn);
            Label lii = new Label(); lii.Text = "版本："; lii.SetBounds(585, 276, 40, 22); Controls.Add(lii);
            imageIndexBox = new ComboBox(); imageIndexBox.DropDownStyle = ComboBoxStyle.DropDownList; imageIndexBox.SetBounds(625, 273, 80, 26); Controls.Add(imageIndexBox);

            testModeBox = new CheckBox();
            testModeBox.Text = "部署完成后开启测试模式（testsigning + nointegritychecks，默认开启）";
            testModeBox.SetBounds(22, 305, 560, 24);
            testModeBox.Checked = true;
            Controls.Add(testModeBox);

            startBtn = new Button(); startBtn.Text = "开始刷机"; startBtn.SetBounds(22, 345, 160, 36); startBtn.Font = new Font("Segoe UI", 10f, FontStyle.Bold); startBtn.Enabled = false;
            startBtn.Click += delegate { DoFlash(); }; Controls.Add(startBtn);
            bar = new ProgressBar(); bar.SetBounds(200, 355, 505, 18); bar.Style = ProgressBarStyle.Marquee; bar.MarqueeAnimationSpeed = 0; Controls.Add(bar);
            status = new Label(); status.Text = "就绪"; status.SetBounds(200, 378, 505, 20); status.ForeColor = Color.DimGray; Controls.Add(status);

            logBox = new TextBox(); logBox.Multiline = true; logBox.ScrollBars = ScrollBars.Vertical; logBox.ReadOnly = true;
            logBox.SetBounds(22, 410, 696, 260); logBox.BackColor = Color.FromArgb(248, 248, 248);
            logBox.Font = new Font("Consolas", 8f); Controls.Add(logBox);

            imagePath = FlasherCore.DefaultImage;
            LoadImages();
            LoadDisks();
            UpdateMode();
        }

        private void UpdateMode()
        {
            bool fresh = modeBox.SelectedIndex == 0;
            winGb.Enabled = fresh;
            bootPartBox.Enabled = !fresh;
            winPartBox.Enabled = !fresh;
            warn.Text = fresh
                ? "注意：会清空所选内存卡的全部数据（包括 emummc / Switch 分区与游戏）；请先备份。"
                : "注意：不重新分区；只格式化所选 Windows 分区，启动分区不格式化（仅覆盖启动文件）。请先备份 Windows 分区数据。";
            UpdateInfo(); UpdateStart();
        }

        private void LoadImages()
        {
            imageIndexBox.Items.Clear();
            List<WimImage> images = FlasherCore.ListWimImages(imagePath);
            if (images.Count == 0) { imageIndexBox.Items.Add(new WimImage { Index = 2, Name = "Windows 11 Pro" }); imageIndexBox.SelectedIndex = 0; }
            else
            {
                foreach (WimImage im in images) imageIndexBox.Items.Add(im);
                int pick = images.FindIndex(delegate(WimImage im) { return im.Name.IndexOf("Pro", StringComparison.OrdinalIgnoreCase) >= 0 && im.Name.IndexOf("Enterprise", StringComparison.OrdinalIgnoreCase) < 0; });
                imageIndexBox.SelectedIndex = pick >= 0 ? pick : 0;
            }
            imagePathLabel.Text = Path.GetFileName(imagePath) + "  (" + imagePath + ")";
        }

        private void ChooseImage()
        {
            using (OpenFileDialog dlg = new OpenFileDialog())
            {
                dlg.Title = "选择 Windows 镜像（ISO / WIM / ESD）";
                dlg.Filter = "Windows 镜像 (*.iso;*.wim;*.esd)|*.iso;*.wim;*.esd|ISO 镜像 (*.iso)|*.iso|WIM/ESD (*.wim;*.esd)|*.wim;*.esd|所有文件 (*.*)|*.*";
                dlg.InitialDirectory = Path.Combine(FlasherCore.PayloadDir, "windows");
                if (dlg.ShowDialog() == DialogResult.OK)
                {
                    List<WimImage> images = FlasherCore.ListWimImages(dlg.FileName);
                    if (images.Count == 0) { MessageBox.Show("无法读取镜像信息（需要 ISO/WIM/ESD，且 wimlib 支持）：\r\n" + dlg.FileName, "镜像错误", MessageBoxButtons.OK, MessageBoxIcon.Error); return; }
                    imagePath = dlg.FileName;
                    LoadImages();
                }
            }
        }

        private void LoadDisks()
        {
            disks = FlasherCore.ListDisks(false); // memory cards only
            diskBox.Items.Clear();
            foreach (DiskInfo d in disks) diskBox.Items.Add(d);
            if (disks.Count > 0) diskBox.SelectedIndex = 0;
            else { bootPartBox.Items.Clear(); winPartBox.Items.Clear(); }
            UpdateInfo(); UpdateStart();
        }

        private void LoadPartitions()
        {
            bootPartBox.Items.Clear(); winPartBox.Items.Clear();
            DiskInfo d = diskBox.SelectedItem as DiskInfo;
            if (d == null) return;
            List<PartitionInfo> parts = FlasherCore.ListPartitions(d.Index);
            int bootSel = -1, winSel = -1;
            foreach (PartitionInfo p in parts)
            {
                bootPartBox.Items.Add(p); winPartBox.Items.Add(p);
                if (p.FileSystem != null && p.FileSystem.IndexOf("FAT", StringComparison.OrdinalIgnoreCase) >= 0 && bootSel < 0) bootSel = bootPartBox.Items.Count - 1;
                if (p.FileSystem != null && p.FileSystem.IndexOf("NTFS", StringComparison.OrdinalIgnoreCase) >= 0 && winSel < 0) winSel = winPartBox.Items.Count - 1;
            }
            if (bootSel >= 0) bootPartBox.SelectedIndex = bootSel;
            if (winSel >= 0) winPartBox.SelectedIndex = winSel;
        }

        private void UpdateInfo()
        {
            DiskInfo d = diskBox.SelectedItem as DiskInfo;
            if (d == null) { info.Text = "未检测到内存卡（SD 卡）"; info.ForeColor = Color.Firebrick; return; }
            if (modeBox.SelectedIndex == 0)
            {
                long totalMB = d.Size / 1048576L;
                long fatMB = totalMB - (long)winGb.Value * 1024L - 2;
                info.Text = string.Format("FAT32 ≈ {0:0.0} GB / Windows ≈ {1} GB", fatMB / 1024.0, winGb.Value);
                long maxGb = totalMB / 1024L - 34;
                if (maxGb >= 32 && winGb.Value > maxGb) winGb.Value = maxGb;
                info.ForeColor = fatMB < 32768 ? Color.Firebrick : Color.DimGray;
            }
            else { info.Text = "不重新分区；请选择启动分区和 Windows 分区"; info.ForeColor = Color.DimGray; }
        }

        private void UpdateStart()
        {
            DiskInfo d = diskBox.SelectedItem as DiskInfo;
            bool ok = d != null && confirm.Checked && imageIndexBox.SelectedItem != null;
            if (ok && modeBox.SelectedIndex == 0)
            {
                long totalMB = d.Size / 1048576L;
                long fatMB = totalMB - (long)winGb.Value * 1024L - 2;
                ok = fatMB >= 32768;
            }
            if (ok && modeBox.SelectedIndex == 1)
            {
                PartitionInfo bp = bootPartBox.SelectedItem as PartitionInfo;
                PartitionInfo wp = winPartBox.SelectedItem as PartitionInfo;
                ok = bp != null && wp != null && bp.PartitionNumber != wp.PartitionNumber;
            }
            startBtn.Enabled = ok && bar.MarqueeAnimationSpeed == 0;
        }

        private void DoFlash()
        {
            DiskInfo d = diskBox.SelectedItem as DiskInfo;
            if (d == null) return;
            bool fresh = modeBox.SelectedIndex == 0;
            PartitionInfo bp = bootPartBox.SelectedItem as PartitionInfo;
            PartitionInfo wp = winPartBox.SelectedItem as PartitionInfo;
            WimImage im = imageIndexBox.SelectedItem as WimImage;
            if (im == null) return;
            string msg = fresh
                ? "即将清空 Disk " + d.Index + "（" + d.Model + "）并重新分区，写入 UEFI + Windows 11 + 驱动。\r\n\r\n继续？"
                : "不会重新分区。将格式化 Windows 分区 " + wp + "\r\n并把启动文件写入 " + bp + "。\r\n\r\n继续？";
            if (MessageBox.Show(msg, "确认刷机", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            startBtn.Enabled = false; refreshBtn.Enabled = false; chooseImageBtn.Enabled = false;
            diskBox.Enabled = false; modeBox.Enabled = false; winGb.Enabled = false; bootPartBox.Enabled = false; winPartBox.Enabled = false; imageIndexBox.Enabled = false; confirm.Enabled = false; testModeBox.Enabled = false;
            bar.MarqueeAnimationSpeed = 30; status.Text = "正在刷机，请勿拔出内存卡 ...";
            logBox.Clear();
            FlasherCore.Sink = delegate(string s) { try { BeginInvoke(new Action(delegate { logBox.AppendText(s + "\r\n"); })); } catch { } };
            int disk = d.Index, gb = (int)winGb.Value, idx = im.Index;
            bool testMode = testModeBox.Checked;
            string img = imagePath;
            FlasherCore.InitLog(Path.Combine(FlasherCore.BaseDir, fresh ? "flasher.log" : "flasher-existing.log"));
            Task<bool> t = Task.Factory.StartNew(delegate
            {
                if (fresh) return FlasherCore.Flash(disk, gb, true, img, idx, false, testMode, true);
                return FlasherCore.FlashExisting(disk, bp, wp, true, img, idx, false, testMode, true);
            });
            t.ContinueWith(delegate(Task<bool> done)
            {
                try
                {
                    BeginInvoke(new Action(delegate
                    {
                        bar.MarqueeAnimationSpeed = 0;
                        status.Text = done.Result ? "刷机完成，重启 Switch 后进入 Windows。" : "刷机失败，查看日志。";
                        refreshBtn.Enabled = true; chooseImageBtn.Enabled = true; diskBox.Enabled = true; modeBox.Enabled = true; imageIndexBox.Enabled = true; confirm.Enabled = true; confirm.Checked = false; testModeBox.Enabled = true;
                        UpdateMode();
                        MessageBox.Show(done.Result ? "刷机完成。\r\n重启 Switch 并选择 Windows 11 ARM64。\r\n首次进入系统会自动安装驱动。" : "刷机失败。\r\n请查看日志：" + FlasherCore.LogFile,
                            "SwitchWOA Flasher", MessageBoxButtons.OK, done.Result ? MessageBoxIcon.Information : MessageBoxIcon.Error);
                    }));
                }
                catch { }
            });
        }
    }

    static class Program
    {
        [STAThread]
        static int Main(string[] args)
        {
            if (args != null && args.Any(delegate(string a) { return a == "--cli"; }))
            {
                int exit = 0;
                FlasherCore.RunCli(args, out exit);
                return exit;
            }
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new FlasherForm());
            return 0;
        }
    }
}
