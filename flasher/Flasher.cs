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
        public override string ToString()
        {
            double gb = Size / 1073741824.0;
            return string.Format("Disk {0}  {1}  {2:0.0} GB  [{3}]", Index, Model, gb, Interface);
        }
    }

    public static class FlasherCore
    {
        public static string BaseDir = AppDomain.CurrentDomain.BaseDirectory;
        public static string PayloadDir { get { return Path.Combine(BaseDir, "payload"); } }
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

        public static List<DiskInfo> ListDisks(bool includeSystem)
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
                    try { di.Size = Convert.ToInt64(d["Size"]); } catch { di.Size = 0; }
                    if (!includeSystem && system.Contains(di.Index)) continue;
                    if (di.Size <= 0) continue;
                    outList.Add(di);
                }
            }
            outList.Sort(delegate(DiskInfo a, DiskInfo b) { return a.Index.CompareTo(b.Index); });
            return outList;
        }

        public static string[] ChooseLetters()
        {
            HashSet<char> used = new HashSet<char>();
            try { foreach (DriveInfo d in DriveInfo.GetDrives()) if (d.Name.Length > 0) used.Add(char.ToUpper(d.Name[0])); } catch { }
            char[] cand = "WXYZVUTSRQPONMLKJIHGFED".ToCharArray();
            List<char> got = new List<char>();
            foreach (char c in cand) { if (!used.Contains(c)) { got.Add(c); if (got.Count == 2) break; } }
            if (got.Count < 2) throw new Exception("No free drive letters");
            return new string[] { got[0].ToString(), got[1].ToString() };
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
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.WindowStyle = ProcessWindowStyle.Hidden;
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
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.WindowStyle = ProcessWindowStyle.Hidden;
            psi.RedirectStandardOutput = true;
            psi.RedirectStandardError = true;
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
                    {
                        if (line.Length > 0) { try { File.AppendAllText(LogFile, "    " + line + "\r\n", Encoding.UTF8); } catch { } }
                    }
                }
                Log("  exit=" + p.ExitCode);
                return p.ExitCode;
            }
        }

        public static void CopyDir(string src, string dst)
        {
            Directory.CreateDirectory(dst);
            foreach (string f in Directory.GetFiles(src))
                File.Copy(f, Path.Combine(dst, Path.GetFileName(f)), true);
            foreach (string d in Directory.GetDirectories(src))
                CopyDir(d, Path.Combine(dst, Path.GetFileName(d)));
        }

        public static bool Flash(int diskIndex, int winGB, bool allowFixed, bool fresh, bool skipWindows)
        {
            try
            {
                if (!IsAdmin()) { Log("ERROR: administrator privileges required"); return false; }
                List<DiskInfo> disks = ListDisks(true);
                DiskInfo disk = disks.FirstOrDefault(delegate(DiskInfo d) { return d.Index == diskIndex; });
                if (disk == null) { Log("ERROR: disk " + diskIndex + " not found"); return false; }
                if (!allowFixed && disk.Interface != null && disk.Interface.IndexOf("USB", StringComparison.OrdinalIgnoreCase) < 0 && disk.Interface.IndexOf("SCSI", StringComparison.OrdinalIgnoreCase) < 0)
                { Log("ERROR: selected disk interface is not USB/SCSI: " + disk.Interface); return false; }
                long totalMB = disk.Size / 1048576L;
                long winMB = (long)winGB * 1024L;
                long fatMB = totalMB - winMB - 2;
                if (winGB < 32) { Log("ERROR: Windows size too small (min 32 GB)"); return false; }
                if (fatMB < 32768) { Log("ERROR: FAT32 partition would be < 32 GB (reduce Windows size)"); return false; }
                string[] letters = ChooseLetters();
                string fl = letters[0], wl = letters[1];
                Log(string.Format("Target: disk {0} {1} {2:0.0} GB; Windows={3} GB; FAT32={4} GB; FAT32={5}: Windows={6}:",
                    disk.Index, disk.Model, disk.Size / 1073741824.0, winGB, fatMB / 1024.0, fl, wl));

                string tmp = Path.Combine(Path.GetTempPath(), "swoa-flash-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(tmp);
                string script = Path.Combine(tmp, "part.txt");
                string[] lines = new string[] {
                    "select disk " + diskIndex,
                    "clean",
                    "convert mbr",
                    "uniqueid disk id=53574F41",
                    "create partition primary size=" + fatMB,
                    "active",
                    "assign letter=" + fl,
                    "create partition primary size=" + winMB,
                    "assign letter=" + wl,
                    "format fs=ntfs quick label=Windows",
                    "rescan",
                    "exit"
                };
                File.WriteAllText(script, string.Join("\r\n", lines) + "\r\n", Encoding.ASCII);
                int rc = RunCmd("diskpart.exe /s \"" + script + "\" >> \"" + LogFile + "\" 2>&1");
                if (rc != 0) { Log("ERROR: diskpart failed"); return false; }
                if (!WaitDrive(wl, 20)) { Log("ERROR: Windows volume " + wl + ": did not appear"); return false; }
                Log("Partitions created");

                // FAT32 > 32GB: format with fat32format (Windows format.exe refuses large FAT32).
                string fat32 = Path.Combine(PayloadDir, "tools", "fat32format.exe");
                WaitDrive(fl, 15);
                string cmd = "(echo y| \"" + fat32 + "\" -c128 " + fl + ":) >> \"" + LogFile + "\" 2>&1";
                int frc = RunCmd(cmd);
                if (!WaitDrive(fl, 30)) { Log("ERROR: FAT32 format failed; exit=" + frc); return false; }
                RunCmd("label " + fl + ": SWITCH SD >> \"" + LogFile + "\" 2>&1");
                Log("FAT32 formatted");

                // Boot payload (Hekate / EFI / wp11 / clean UEFI).
                string bootSrc = Path.Combine(PayloadDir, "boot");
                Log("Copying boot payload ...");
                CopyDir(bootSrc, fl + ":\\");
                Log("Boot payload copied");

                // Bind BCD to the new partition offsets (MBR signature SWOA set above).
                string bcd = fl + ":\\EFI\\Microsoft\\Boot\\BCD";
                RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {bootmgr} device partition=" + fl + ": >> \"" + LogFile + "\" 2>&1");
                RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {default} device partition=" + wl + ": >> \"" + LogFile + "\" 2>&1");
                RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {default} osdevice partition=" + wl + ": >> \"" + LogFile + "\" 2>&1");
                RunCmd("bcdedit.exe /store \"" + bcd + "\" /set {bootmgr} path \\EFI\\Microsoft\\Boot\\bootmgfw.efi >> \"" + LogFile + "\" 2>&1");
                int brc = RunCmd("bcdedit.exe /store \"" + bcd + "\" /enum {default} >> \"" + LogFile + "\" 2>&1");
                if (brc != 0) { Log("ERROR: BCD verification failed"); return false; }
                Log("BCD updated");

                // Apply Windows 11 Pro (index 2) from the 23H2 image.
                if (!skipWindows)
                {
                    string wim = Path.Combine(PayloadDir, "windows", "install.wim");
                    string wimlib = Path.Combine(PayloadDir, "tools", "wimlib-imagex.exe");
                    Log("Applying Windows image (this can take several minutes) ...");
                    int wrc = RunExe(wimlib, "apply \"" + wim + "\" 2 " + wl + ":\\", Path.Combine(PayloadDir, "tools"));
                    if (wrc != 0) { Log("ERROR: wimlib apply failed; exit=" + wrc); return false; }
                    if (!File.Exists(wl + ":\\Windows\\System32\\winload.efi")) { Log("ERROR: Windows image apply did not produce winload.efi"); return false; }
                    Log("Windows image applied");
                }
                else
                {
                    Log("SKIP Windows image apply (test mode)");
                }

                // Driver/setup payload: SetupComplete.cmd runs automatically at end of OOBE.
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

                try { Directory.Delete(tmp, true); } catch { }
                Log("DONE: flashing complete. Reboot the Switch and boot Windows.");
                return true;
            }
            catch (Exception ex)
            {
                Log("ERROR: " + ex.ToString());
                return false;
            }
        }

        public static int RunCli(string[] args, out int exitCode)
        {
            int disk = -1, gb = 256;
            bool allowFixed = false, yes = false, skipWindows = false;
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i] == "--disk" && i + 1 < args.Length) disk = int.Parse(args[++i]);
                else if (args[i] == "--win-gb" && i + 1 < args.Length) gb = int.Parse(args[++i]);
                else if (args[i] == "--allow-fixed") allowFixed = true;
                else if (args[i] == "--skip-windows") skipWindows = true;
                else if (args[i] == "--yes") yes = true;
            }
            if (disk < 0) { exitCode = 2; return 0; }
            if (!yes) { exitCode = 2; return 0; }
            string lf = Path.Combine(BaseDir, "flasher-cli.log");
            InitLog(lf);
            bool ok = Flash(disk, gb, allowFixed, true, skipWindows);
            exitCode = ok ? 0 : 1;
            return 0;
        }
    }

    public class FlasherForm : Form
    {
        private ComboBox diskBox;
        private NumericUpDown winGb;
        private Label info;
        private CheckBox confirm;
        private Button startBtn;
        private Button refreshBtn;
        private ProgressBar bar;
        private TextBox logBox;
        private Label status;
        private List<DiskInfo> disks;

        public FlasherForm()
        {
            Text = "Switch OLED · Windows 11 ARM64 一键刷机";
            ClientSize = new Size(700, 560);
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            Font = new Font("Segoe UI", 9f);
            BackColor = Color.White;

            Label title = new Label();
            title.Text = "Nintendo Switch OLED  ·  Windows 11 ARM64 一键刷机";
            title.Font = new Font("Segoe UI", 13f, FontStyle.Bold);
            title.SetBounds(20, 15, 660, 30);
            Controls.Add(title);

            Label sub = new Label();
            sub.Text = "内置 UEFI / Windows 11 23H2 / 全部驱动；选择内存卡并设置 Windows 分区大小。";
            sub.ForeColor = Color.DimGray;
            sub.SetBounds(22, 46, 660, 20);
            Controls.Add(sub);

            Label l1 = new Label(); l1.Text = "目标内存卡："; l1.SetBounds(22, 83, 90, 22); Controls.Add(l1);
            diskBox = new ComboBox(); diskBox.DropDownStyle = ComboBoxStyle.DropDownList; diskBox.SetBounds(115, 80, 530, 26); Controls.Add(diskBox);

            Label l2 = new Label(); l2.Text = "Windows 分区 (GB)："; l2.SetBounds(22, 120, 130, 22); Controls.Add(l2);
            winGb = new NumericUpDown(); winGb.Minimum = 64; winGb.Maximum = 768; winGb.Value = 256; winGb.SetBounds(160, 117, 100, 26); winGb.ValueChanged += delegate { UpdateInfo(); }; Controls.Add(winGb);

            info = new Label(); info.SetBounds(280, 120, 390, 22); info.ForeColor = Color.DimGray; Controls.Add(info);

            Label warn = new Label();
            warn.Text = "注意：会清空所选内存卡的全部数据（包括 emummc / Switch 分区与游戏）；请先备份。";
            warn.ForeColor = Color.Firebrick;
            warn.SetBounds(22, 155, 660, 22);
            Controls.Add(warn);

            confirm = new CheckBox();
            confirm.Text = "我已确认目标卡正确，并了解数据会被清空";
            confirm.SetBounds(22, 185, 500, 24);
            confirm.CheckedChanged += delegate { UpdateStart(); };
            Controls.Add(confirm);

            refreshBtn = new Button(); refreshBtn.Text = "刷新磁盘"; refreshBtn.SetBounds(590, 182, 90, 28); refreshBtn.Click += delegate { LoadDisks(); }; Controls.Add(refreshBtn);

            startBtn = new Button(); startBtn.Text = "开始刷机"; startBtn.SetBounds(22, 225, 160, 36); startBtn.Font = new Font("Segoe UI", 10f, FontStyle.Bold); startBtn.Enabled = false; startBtn.Click += delegate { DoFlash(); }; Controls.Add(startBtn);

            bar = new ProgressBar(); bar.SetBounds(200, 235, 480, 18); bar.Style = ProgressBarStyle.Marquee; bar.MarqueeAnimationSpeed = 0; Controls.Add(bar);

            status = new Label(); status.Text = "就绪"; status.SetBounds(200, 258, 480, 20); status.ForeColor = Color.DimGray; Controls.Add(status);

            logBox = new TextBox();
            logBox.Multiline = true; logBox.ScrollBars = ScrollBars.Vertical; logBox.ReadOnly = true;
            logBox.SetBounds(22, 290, 658, 250);
            logBox.BackColor = Color.FromArgb(248, 248, 248);
            logBox.Font = new Font("Consolas", 8f);
            Controls.Add(logBox);

            LoadDisks();
        }

        private void LoadDisks()
        {
            disks = FlasherCore.ListDisks(false);
            diskBox.Items.Clear();
            foreach (DiskInfo d in disks) diskBox.Items.Add(d);
            if (disks.Count > 0) diskBox.SelectedIndex = 0;
            UpdateInfo();
            UpdateStart();
        }

        private void UpdateInfo()
        {
            DiskInfo d = diskBox.SelectedItem as DiskInfo;
            if (d == null) { info.Text = "未找到可刷写的磁盘"; return; }
            long totalMB = d.Size / 1048576L;
            long fatMB = totalMB - (long)winGb.Value * 1024L - 2;
            info.Text = string.Format("FAT32 ≈ {0:0.0} GB / Windows ≈ {1} GB", fatMB / 1024.0, winGb.Value);
            long maxGb = totalMB / 1024L - 34;
            if (maxGb >= 64 && winGb.Value > maxGb) winGb.Value = maxGb;
            if (fatMB < 32768) info.ForeColor = Color.Firebrick; else info.ForeColor = Color.DimGray;
        }

        private void UpdateStart()
        {
            DiskInfo d = diskBox.SelectedItem as DiskInfo;
            bool ok = d != null && confirm.Checked;
            if (ok)
            {
                long totalMB = d.Size / 1048576L;
                long fatMB = totalMB - (long)winGb.Value * 1024L - 2;
                ok = fatMB >= 32768;
            }
            startBtn.Enabled = ok && bar.MarqueeAnimationSpeed == 0;
        }

        private void DoFlash()
        {
            DiskInfo d = diskBox.SelectedItem as DiskInfo;
            if (d == null) return;
            if (MessageBox.Show("即将清空 Disk " + d.Index + "（" + d.Model + "），并写入 UEFI + Windows 11 + 驱动。\r\n\r\n继续？",
                "确认刷机", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            startBtn.Enabled = false; refreshBtn.Enabled = false; diskBox.Enabled = false; winGb.Enabled = false; confirm.Enabled = false;
            bar.MarqueeAnimationSpeed = 30; status.Text = "正在刷机，请勿拔出内存卡 ...";
            logBox.Clear();
            FlasherCore.Sink = delegate(string s) { try { BeginInvoke(new Action(delegate { logBox.AppendText(s + "\r\n"); })); } catch { } };
            int disk = d.Index, gb = (int)winGb.Value;
            FlasherCore.InitLog(Path.Combine(FlasherCore.BaseDir, "flasher.log"));
            Task<bool> t = Task.Factory.StartNew(delegate { return FlasherCore.Flash(disk, gb, true, true, false); });
            t.ContinueWith(delegate(Task<bool> done)
            {
                try
                {
                    BeginInvoke(new Action(delegate
                    {
                        bar.MarqueeAnimationSpeed = 0; status.Text = done.Result ? "刷机完成，重启 Switch 后进入 Windows。" : "刷机失败，查看日志。";
                        startBtn.Enabled = false; refreshBtn.Enabled = true; diskBox.Enabled = true; winGb.Enabled = true; confirm.Enabled = true; confirm.Checked = false;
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
