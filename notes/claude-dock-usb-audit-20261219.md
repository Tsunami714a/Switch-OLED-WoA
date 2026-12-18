# Claude dock USB audit — Switch OLED (2026-12-19)

> Source: VPS Claude Code read-only audit (`claude-opus-5-5`, `--effort max`), 2026-12-19. 65 turns, about 57 minutes. No hardware touched; scratch work went to `/tmp/audit-dock-usb/`. Report text follows. See `notes/dock-usb-20261219.md` for the latest status and the E1–E6 checks.

# Dock USB hub audit: Switch OLED (T210B01), Windows 11 ARM64, 2026-12-19

## Bottom line

- **Where it fails:** the hub connects and the port reset succeeds, then the very first descriptor request fails.
  - The failure survives everything that leaves the USB2 link itself alone: cold boots, a full dock AC power cycle, HDMI unplugged, HubOn resends, and a root-hub restart minutes after PD had settled.
  - Two causes remain: **(a)** the Switch-side USB2 pad settings that UEFI programs in `XuPads()`, or **(b)** hardware on the D+/D− path (dock plug, Switch USB-C port, or the dock hub's high-speed side).
  - PD/DP timing, switchbattery, stale Windows state and dock MCU state are now unlikely.
- **U14 was a real test but a narrow one.** I confirmed from the machine code that U14 is in the running image. Whether its squelch change did anything depends on a fuse field that was never logged, and mainline's own rule probably gives squelch 2 on this chip anyway.
  - Don't rebuild UEFI again without data.
- **Hardware has never been ruled out.** Nobody has shown this dock's USB working on this unit under stock Switch firmware (HOS) or Linux (L4T).
  - One boot settles it. The L4T boot also gives the reference ("golden") pad values.
  - **The L4T golden dump (U7) is now the right next step**, together with a UEFI Shell register dump that needs no build.
- **switchbattery v31:** with `HubResend=0` and `HubResendForce=0`, nothing resends HubOn or resets the PD chip.
  - `DockHubResend*` and `PdResets` are stale by construction.
  - There is one latent hazard worth fixing (§3), but it is not this bug.

## Verified facts

- **V1. U14 is in the running image.** I extracted SdMmcDxe (53,248 bytes) from all three images and compared the `XuPads` code:
  - The running image has the 0x088 clear mask `0x2C00003F`, the 0x08C mask `0x7C00007F` and the 0x284 set value `0x3A`.
  - The no-U14 image and v4 still read the squelch from fuse bits [31:29].
- **V2. UEFI does no PD, DP or HubOn.** `DpAltModeDxe` is commented out of the .fdf/.dsc.
  - There is no legacy EHCI on pad 0.
  - Port 0 is set to OTG (0x008=3) with ID forced to ground (0xC60).
  - The Falcon "messages enabled" command is never sent.
  - The dock hub therefore only appears after switchbattery's HubOn, as a hot-plug on root port 5.
- **V3. `XuPads` versus mainline `tegra210_usb2_phy_power_on` (xusb-tegra210.c:1952–2110):**
  - **0x080 bit 0 (PD_CHG, charger detect):** UEFI clears it (SdMmc.c:1779). Mainline never touches 0x080.
  - **USB2 tracking clock:** UEFI leaves it on (:1781). Mainline turns it off after tracking (:2100).
  - **HS drive current:** UEFI uses fuse + 6. Mainline uses fuse + a per-board offset from the device tree.
  - **Squelch:** UEFI always uses 2. Mainline uses 2 only when the chip's minor revision (HIDREV bits [19:16]) is 0 or 1. Mariko's minor revision is unknown, so mainline may well pick 2 too.
  - Fuse bit layout is the original-Switch (T210) layout in both; neither is validated on Mariko (T210B01).
- **V4. U14's squelch change may have been a no-op.** Before U14, squelch came from fuse bits [31:29], and that value is only shown on screen when UEFI fails.
- **V5. Which switchbattery values are fresh:**
  - `DockHubResend`, `DockHubResendCount` and `DockHubResendForce` are only written at switchbattery.c:1113–1114 and :1136–1138. Those lines can't run while the knobs are 0, so the values are from an earlier boot.
  - `PdResets` is only written at :669–670, which needs `PdReset=1`. Stale.
  - `DockOldHub` is written every poll (:1080). Fresh.
  - `DockPhase`, `DockNintendo` and `DockHubReady` are only written when the phase changes (:1085–1091).
  - `DockNintendo=1` with `DockHubReady=1` means a full handshake that ended in a successful HubOn. The "adopt existing DP" shortcut would have written 0 for both.
- **V6. Room for UEFI changes.** SdMmcDxe has 941 bytes free in .text, so one-line `XuPads` variants won't change the module size or the firmware layout.
- **V7. A UEFI Shell with the `mm` register-read command is in the image.**
  - It is registered as the "UEFI Shell" boot option (PlatformBm.c:685–688).
  - UEFI runs its USB setup (`XusbPrepare`) before launching any boot option, including the Shell.
  - So the exact UEFI-programmed register values can be read without any build.
- **V8. No known Linux host-side workaround is missing from Windows.** Mainline's only T210 USB2 runtime workaround (`tegra210_utmi_port_reset`, :3086) sets ID floating with a VBUS override, which is device-mode behaviour.

## 1. Root-cause ranking

1. **Switch-side USB2 pad 0 settings (`XuPads`) differ from what HOS/L4T use.** Likelihood: high.
   - **Predicts:** fails only under Windows/UEFI; the same dock works in HOS/L4T; the Windows trace shows transaction errors or timeouts on the first descriptor read; the golden dump differs in at least one field.
   - **For:** failure right after reset; persists through every non-PHY change; the earlier pattern (a full-speed keyboard worked through the hub, high-speed devices failed); the V3 deviations; Mariko isn't covered by mainline tuning; U14 changed very little.
   - **Against:** the same settings (minus U14) apparently enumerated on some earlier boots. That would make the settings marginal rather than plainly wrong; the phantom hub's dates will show this.
2. **Hardware on the USB2 path: dock plug/Switch port D+/D− contacts, or the hub's high-speed side (PHY, crystal, power rail).** Likelihood: medium-high. This is the cheapest to settle.
   - **Predicts:** also fails in HOS/L4T (no dock LAN in HOS; `error -71/-110` or a 12M hub in L4T).
   - **For:** same symptom; D+/D− are separate from CC (PD works) and from the SuperSpeed lanes (DP works); "worked sometimes, now never" fits degradation; high-speed devices failing behind a working hub fits a weak hub.
   - **Against:** nothing yet. It has never been tested outside Windows.
3. **PD/DP handshake vs. USB attach (a race, or L4T enabling host mode only after HubOn).** Likelihood: low.
   - **Against:** a steady-state root-hub restart failed; forced HubOn resends, HDMI unplugged and the dock power cycle all made no difference.
4. **Windows USB stack missing Tegra-specific glue (XFW0/firmware mailbox).** Likelihood: low.
   - **Against:** the hub has enumerated under Windows before, and V8.
5. **switchbattery disturbing the hub.** Likelihood: low. The snapshot shows one clean handshake, the resend paths can't run, and the failure persists in steady state.
6. **UEFI controller setup other than pads (PLLs, clocks, firmware).** Likelihood: low. The controller and root hub work and connect plus reset succeed.
   - It moves up only if the phantom hub turns out to have run at full speed (no HS ever proven).
7. **Dock MCU firmware state.** Likelihood: low. The AC power cycle didn't help, and the handshake and HubOn complete.
8. **Stale Windows per-device state.** Likelihood: very low. The failure happens before the device has an ID, so no per-device setting can apply.

## 2. Experiments, cheapest first

**2A. Windows read-only checks: current boot, no reboot (admin PowerShell over SSH)**

```powershell
# E1 Phantom hub: speed at its last good enumeration and when that was
$hub='USB\VID_057E&PID_200C\MSFT20FW1000'
Get-PnpDeviceProperty -InstanceId $hub -KeyName DEVPKEY_Device_CompatibleIds,DEVPKEY_Device_LastArrivalDate,DEVPKEY_Device_LastRemovalDate,DEVPKEY_Device_FirstInstallDate | fl KeyName,Data
Get-PnpDevice | ? InstanceId -match 'VID_057E' | ft Status,FriendlyName,InstanceId -Auto   # any SuperSpeed half / other Nintendo nodes
# E2 Devices that ever enumerated behind the hub
Get-PnpDevice | ? InstanceId -like 'USB*' | % { $par=(Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent -EA 0).Data
  if ($par -eq $hub) { [pscustomobject]@{Id=$_.InstanceId;Status=$_.Status;Name=$_.FriendlyName;
    Last=(Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_LastArrivalDate).Data} } } | ft -Auto
# E3 The failing node
$err='USB\VID_0000&PID_0002\4&355858D2&0&5'
Get-PnpDeviceProperty -InstanceId $err -KeyName DEVPKEY_Device_ProblemCode,DEVPKEY_Device_ProblemStatus,DEVPKEY_Device_LastArrivalDate | fl KeyName,Data
# E4 Plug-and-play history (400/410 = configured/started, 411 = failed start)
Get-WinEvent -LogName 'Microsoft-Windows-Kernel-PnP/Configuration' -EA 0 | ? { $_.Message -match 'VID_057E&PID_200C|VID_0000&PID_000' } |
  select TimeCreated,Id,@{n='T';e={($_.Message -split "`r?`n")[0..3] -join ' | '}} | ft -Wrap
# E5 Boot type (0 = cold, 1 = fast startup/hybrid) and the XFW0 node
Get-WinEvent -FilterHashtable @{LogName='System';ProviderName='Microsoft-Windows-Kernel-Boot';Id=27} -MaxEvents 5 | ft TimeCreated,Message -Wrap
powercfg /a
Get-PnpDevice | ? { $_.InstanceId -match 'SWOA0D02|PNP0D10|ROOT_HUB30' } | ft Status,Problem,FriendlyName,InstanceId -Auto
# E6 Are the switchbattery values from this boot? (read twice, 60 s apart)
$p='HKLM:\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters'
$k='DockHeartbeat','LastPdOkTickLo','DockPhase','DockAdoptInherited','UsbcState','UsbcChanges','UsbcSinkToHost','DockI2cErrors','PdResetEnabled','DockProtocolStatus','UsbcDataRole','UsbcContractMv'
$a=gp $p; sleep 60; $b=gp $p; $k | % { '{0,-20} {1,12} {2,12}' -f $_,$a.$_,$b.$_ }
```

How to read the results:

- **E1 compatible IDs:**
  - `Prot_00` means the hub last ran at full speed, so high speed was never shown to work on this path. That points at chirp/squelch, or the PLL (hypothesis 6).
  - `Prot_01` or `Prot_02` means the hub reached high speed at least once.
- **E1 `LastArrivalDate`:** compare it with your own log of which UEFI image and switchbattery build were running then.
  - If it falls under an image with the same `XuPads`, those settings *can* work. Hypothesis 2 (hardware/marginal) then moves to the top: do the HOS/L4T test (2D) before anything else.
- **E5:** if boot type is 1, a "cold boot" doesn't restart switchbattery. Use `shutdown /s /t 0` (always a full shutdown).
- **E6:** `DockHeartbeat` and `LastPdOkTickLo` must increase between the two reads. `UsbcChanges`, `UsbcSinkToHost` and `DockI2cErrors` must stay the same.

**2B. UEFI Shell register dump: no build, one boot, can be done handheld (pad settings don't depend on the dock)**

Put this in `startup.nsh` in the root of the SD card's FAT partition (and the Windows boot partition, if it's on the same card). Boot the "UEFI Shell" entry from the UEFI boot menu. When it finishes, hold POWER to turn off, then delete the file.

```
@echo -off
mm 70000804 -w 4 -n >a fs0:\xu-uefi.txt
for %a in 004 008 014 020 024 028 080 084 088 08C 284 288 360 5A0 C60
  mm 7009F%a -w 4 -n >>a fs0:\xu-uefi.txt
endfor
for %a in 014 298 6CC 0C0 0CC 480 484 488 52C
  mm 60006%a -w 4 -n >>a fs0:\xu-uefi.txt
endfor
mm 7000F9F0 -w 4 -n >>a fs0:\xu-uefi.txt
mm 7000FB50 -w 4 -n >>a fs0:\xu-uefi.txt
```

- The fuse reads are last on purpose (UEFI turned the fuse clock on). If the shell rejects `for`, write the lines out one by one.
- `7000F9F0[31:29]` shows what pre-U14 images used for squelch; if it is 2, U14's squelch change did nothing.
- HIDREV bits [19:16] show what mainline would choose for squelch.

**2C. One cold boot with a boot-time USB trace and fresh switchbattery values (no build)**

```powershell
ni C:\Traces -ItemType Directory -Force | Out-Null
@'
"Microsoft-Windows-USB-USBXHCI" 0xFFFFFFFFFFFFFFFF 0x5
"Microsoft-Windows-USB-UCX" 0xFFFFFFFFFFFFFFFF 0x5
"Microsoft-Windows-USB-USBHUB3" 0xFFFFFFFFFFFFFFFF 0x5
'@ | Set-Content -Encoding Ascii C:\Traces\usbprov.txt
logman create trace autosession\UsbBoot -pf C:\Traces\usbprov.txt -o C:\Traces\UsbBoot.etl -nb 128 640 -bs 128 -max 512
reg export 'HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters' C:\Traces\sb-before.reg /y
'DockPhase','DockNintendo','DockHubReady','DockConfigured','DockProtocolStatus','DockAdoptInherited','DockHubResend','DockHubResendCount','DockHubResendForce','DockHubResendFailed','DockHpdEdge','DockI2cErrors','DockAlertLost','DockInputPolicyStatus','PdResets','PdResetSkipped','UsbcSinkToHost','UsbcChanges','UsbcHostBranch','UsbcSinkStatus','UsbcDataRole','UsbcContractMv','DpAltUps' |
  % { Set-ItemProperty -Path $p -Name $_ -Value 0xFFFFFFFF -Type DWord }   # 0xFFFFFFFF / -1 = "not written this boot"
shutdown /s /t 0
# --- power on docked, wait 2 minutes after the desktop appears, then:
logman stop UsbBoot -ets; logman delete autosession\UsbBoot
gci C:\Traces\UsbBoot*.etl | % { Get-WinEvent -Path $_.FullName -Oldest } | select TimeCreated,ProviderName,Id,Message | Export-Csv C:\Traces\UsbBoot.csv -NoTypeInformation
gp $p | fl
```

The 8 knobs (`DpAlt`, `PdPoll`, `PdReset`, `AdoptInheritedDp`, `HubResend`, `HubResendMax`, `HubResendForce`, `HubResendForceMax`) are left alone.

What to look for in the trace for root port 5:

- **Link speed after reset:** high vs. full speed.
- **How the descriptor read ended:**
  - Transaction error or timeout means a signal/PHY problem (hypotheses 1/2).
  - Stall means the device answered but refused (dock/protocol state).
  - Babble means noise.
- **Any disconnect between retries:** that would mean hub power dropped, which points at switchbattery or dock power.

Then, still in the same boot, force a steady-state re-enumeration. This is a port-level action, not a dock hot-plug:

```powershell
logman start UsbNow -ets -pf C:\Traces\usbprov.txt -o C:\Traces\UsbNow.etl -nb 128 640 -bs 128
pnputil /remove-device "USB\VID_0000&PID_0002\4&355858D2&0&5"; pnputil /scan-devices; sleep 20
logman stop UsbNow -ets
```

Control boots, one cold boot each, changing one thing at a time:

- **C1, no HubOn (`DpAlt=0`):** expect nothing at all on port 5. If an error device still appears, something other than the HubOn-powered hub is pulling D+ up, which reopens hypothesis 3. Charging and TV output are limited in this boot; set it back to 1 afterwards.
- **C2, bare dock:** unplug every USB device, the LAN cable and HDMI from the dock while the Switch is off. Under hypotheses 1/2 it still fails. If it works, a downstream device or cable was the problem.

**2D. Hardware verdict plus golden dump in L4T (no build).** See §4 for HOS. Boot L4T docked: insert the Switch while it is off and use Hekate `autoboot`, because the screen is hidden in the dock.

```bash
sudo -s
lsusb -t; lsusb; cat /sys/devices/soc0/revision 2>/dev/null
dmesg | grep -iE 'bm92|xusb|xhci|usb [0-9]-|descriptor|error -(71|110)' | tail -n 80
command -v busybox >/dev/null || apt-get install -y busybox
r(){ for a in "$@"; do printf '%s %s\n' "$a" "$(busybox devmem "$a" 32)"; done; }
r 0x70000804 0x60006014 0x60006298 0x600066CC 0x600060C0 0x600060CC 0x60006480 0x60006484 0x60006488 0x6000652C
for o in 004 008 014 020 024 028 080 084 088 08C 284 288 360 5A0 C60; do r 0x7009F$o; done
[ $(( $(busybox devmem 0x60006014 32) & 0x80 )) -ne 0 ] && r 0x7000F9F0 0x7000FB50   # fuses only if their clock is on
st=$(cat /sys/bus/platform/devices/70090000.xusb/power/runtime_status 2>/dev/null); echo "xusb=$st"
[ "$st" = active ] && { cl=$(( $(busybox devmem 0x70090000 32) & 0xFF ))
  for n in 1 2 3 4 5 6 7 8 9; do r $(printf '0x%X' $((0x70090000+cl+0x400+0x10*(n-1)))); done; }
```

All of these are reads only. The xHCI registers are read only while the controller is active.

Compare field by field: L4T on one side, the 2B shell dump or the values computed from the fuse on the other.

| Register | Field | UEFI U14 value | What to compare / why |
|---|---|---|---|
| 0x284 | [2:0] squelch, [5:3] disconnect | 2, 7 | most likely culprit |
| 0x088 | [5:0] HS drive current; bits 26/27/29 power-downs | fuse[5:0]+6; 0 | L4T value − fuse = the offset L4T uses |
| 0x08C | [6:3] termination, [30:26] pull-down, [2:0] | fuse[10:7], fuse-ext[4:0], 0 | a mismatch means Mariko's fuse layout differs |
| 0x084 | [8:6] VREG | 0b010 | |
| 0x080 | bit 0 PD_CHG; bits 18/22 status | 0 | L4T = 1 confirms the UEFI deviation |
| 0x008 | [1:0] port role | 3 (OTG) | |
| 0xC60 | [21:18] ID, [17:16], bit 14 | 0, 1, 0 | |
| CAR 0x298 | bit 18 tracking clock | 1 | |
| CAR 0x6CC | [7:0] tracking clock divider | 6 | |
| xHCI port 5 status | [13:10] speed | — | 3 = high speed when the hub works |

Optional A/B test in L4T. It changes a register, so it's your call; a reboot undoes it. Only do it for fields that differ:

```bash
v=$(busybox devmem 0x7009F284 32); busybox devmem 0x7009F284 32 $(( (v & ~7) | 2 ))   # inject the UEFI value
usbreset 057e:200c; sleep 3; lsusb -t; dmesg | tail -20; busybox devmem 0x7009F284 32 $v   # then restore
```

If injecting the UEFI value breaks the hub in L4T, that field is proven to be the cause.

**2E. UEFI variant: only after 2B, 2D and the HOS test.** Don't build a blind "squelch 0" image:

- mainline itself probably uses 2 on this chip;
- the pre-U14 fuse value is unknown;
- the L4T value is one boot away.

Once the data are in, add these defines above `XuPads` in SdMmc.c (U14). The defaults reproduce U14. Change one knob per image, set from the dump:

```c
#define XU_HS_OFFSET     6U  // 0x088[5:0] = fuse[5:0] + offset
#define XU_SQUELCH       2U  // 0x284[2:0]
#define XU_DISCON        7U  // 0x284[5:3]
#define XU_PORT_CAP      3U  // 0x008[1:0]: 3 = OTG (U14), 1 = host-only
#define XU_PD_CHG_CLEAR  1   // 1 = U14; 0 = leave PD_CHG at its reset value, like Linux
#define XU_TRK_CLK_OFF   0   // 1 = turn the tracking clock off after tracking, like Linux
```

Then replace lines 1771–1787 with:

```c
    Hs = ((Cal & 0x3F) + XU_HS_OFFSET) & 0x3F;
    WpRm(XU_PAD, 0x004, 3U | (3U << 18), 1U | BIT18);
    WpRm(XU_PAD, 0x008, 3U, XU_PORT_CAP);
    WpRm(XU_PAD, 0x088, 0x3FU | BIT26 | BIT27 | BIT29, Hs);
    WpRm(XU_PAD, 0x08C, BIT2 | 3U | (0xFU << 3) | (0x1FU << 26), ((Cal >> 7) & 0xF) << 3 | ((Ext & 0x1F) << 26));
#if XU_PORT_CAP == 1
    WpRm(XU_PAD, 0x084, 7U << 6, BIT6);             // Linux host: VREG_FIX18=1, VREG_LEV=0
#else
    WpRm(XU_PAD, 0x084, 7U << 6, BIT7);             // Linux OTG: VREG_LEV=1 (U14)
#endif
#if XU_PD_CHG_CLEAR
    WpRm(XU_PAD, 0x080, BIT0, 0);
#endif
    WpRm(XU_CAR, 0x6CC, 0xE00000FFU, 6);
    WpWr(XU_CAR, 0x29C, BIT18);
    WpRm(XU_PAD, 0x288, (0x7FU << 12) | (0x7FU << 19), (0x1EU << 12) | (0xAU << 19));
    WpRm(XU_PAD, 0x284, BIT11 | 0x3FU, (XU_DISCON << 3) | XU_SQUELCH);
    RamUs(1);
    WpRm(XU_PAD, 0x288, BIT26, 0);
    RamUs(100);
#if XU_TRK_CLK_OFF
    WpWr(XU_CAR, 0x2A0, BIT18);                     // tracking clock off, as Linux does after tracking
#endif
```

Expected effect of each knob:

- **Squelch, disconnect level, drive current:** the likely fix if L4T's values differ. Expected result: the hub enumerates at high speed.
- **Termination/pull-down mismatch:** if these differ, the Mariko fuse layout is different and the formula itself needs fixing.
- **PD_CHG and the tracking clock:** low-to-unknown effect; just match L4T.
- **Host-only port role:** only if L4T shows port role 1; expect little effect.

Before flashing any variant:

- Build at the 20-character WORKSPACE path, GCC 11.4, DEBUG.
- The extracted SdMmcDxe must still be 53,248 bytes. Only line-number constants in the DEBUG build may differ.
- Every other firmware module must be byte-identical to the U14 image.
- Disassemble `XuPads` and check the new constants, as in V1.
- Keep U14 as a fallback entry in Hekate.

**2F. Optional small switchbattery diagnostic build (no UEFI risk).** It does two things:

- Snapshots the pad registers and the port status at start, at Ready and 10 s after Ready (port 5's speed and state while failing).
- Applies pad overrides before HubOn, or at runtime, so values can be swept with `pnputil /remove-device` + `/scan-devices` and no reboots.

All overrides are off by default.

```c
static VOID SwBatXuSnap(WCHAR Tag)   /* read-only */
{
    static const USHORT PadO[] = {0x004,0x008,0x014,0x020,0x024,0x028,0x080,0x084,0x088,0x08C,0x284,0x288,0x360,0x5A0,0xC60};
    static const USHORT CarO[] = {0x00C,0x014,0x018,0x0C0,0x0CC,0x298,0x480,0x484,0x488,0x52C,0x6CC};
    PHYSICAL_ADDRESS Pa; volatile ULONG *Car, *Pad, *Hc; WCHAR N[16]; ULONG I;
    Pa.QuadPart = 0x60006000ULL; Car = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    Pa.QuadPart = 0x7009F000ULL; Pad = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    if (Car && Pad) {
        for (I = 0; I < ARRAYSIZE(CarO); ++I) { RtlStringCbPrintfW(N, sizeof(N), L"Xu%cC%03X", Tag, CarO[I]); SwBatTrace(N, Car[CarO[I] / 4]); }
        for (I = 0; I < ARRAYSIZE(PadO); ++I) { RtlStringCbPrintfW(N, sizeof(N), L"Xu%cP%03X", Tag, PadO[I]); SwBatTrace(N, Pad[PadO[I] / 4]); }
        if (!(Car[USBP_CAR_RST_U] & USBP_CAR_XUSB) && (Car[USBP_CAR_ENB_U] & USBP_CAR_XUSB)) {
            Pa.QuadPart = 0x70090000ULL; Hc = MmMapIoSpace(Pa, 0x1000, MmNonCached);
            if (Hc) { ULONG Cap = Hc[0] & 0xFF, Ports = Hc[1] >> 24;
                for (I = 1; I <= Ports && I <= 9; ++I) { RtlStringCbPrintfW(N, sizeof(N), L"Xu%cS%u", Tag, I);
                    SwBatTrace(N, Hc[(Cap + 0x400 + 0x10 * (I - 1)) / 4]); }
                MmUnmapIoSpace((PVOID)Hc, 0x1000); }
        }
    }
    if (Pad) MmUnmapIoSpace((PVOID)Pad, 0x1000);
    if (Car) MmUnmapIoSpace((PVOID)Car, 0x1000);
}
static VOID SwBatXuOverride(VOID)    /* opt-in; pad 0 analog fields only */
{
    ULONG Sq = SwBatRegGet(L"PadSquelch", MAXULONG), Dc = SwBatRegGet(L"PadDiscon", MAXULONG);
    ULONG Hs = SwBatRegGet(L"PadHsCurr", MAXULONG), Chg = SwBatRegGet(L"PadChgPd", MAXULONG);
    ULONG Trk = SwBatRegGet(L"PadTrkClkOff", 0), Done = 0, V;
    PHYSICAL_ADDRESS Pa; volatile ULONG *Pad, *Car;
    Pa.QuadPart = 0x7009F000ULL; Pad = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    Pa.QuadPart = 0x60006000ULL; Car = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    if (Pad && Car) {
        V = Pad[0x284 / 4];
        if (Sq <= 7) { V = (V & ~7u) | Sq; Done |= 1; }
        if (Dc <= 7) { V = (V & ~(7u << 3)) | (Dc << 3); Done |= 2; }
        if (Done) Pad[0x284 / 4] = V;
        if (Hs <= 63) { Pad[0x088 / 4] = (Pad[0x088 / 4] & ~0x3Fu) | Hs; Done |= 4; }
        if (Chg <= 1) { Pad[0x080 / 4] = (Pad[0x080 / 4] & ~1u) | Chg; Done |= 8; }
        if (Trk == 1) { Car[0x2A0 / 4] = 1u << 18; Done |= 16; }
    }
    if (Car) MmUnmapIoSpace((PVOID)Car, 0x1000);
    if (Pad) MmUnmapIoSpace((PVOID)Pad, 0x1000);
    SwBatTrace(L"PadOverrideDone", Done);
}
```

Where to hook it in:

- **Before `SwBatUsbcStart` at :1911:** call `SwBatXuSnap(L'S'); SwBatXuOverride(); SwBatXuSnap(L'O');`.
- **In `SwBatDockPoll` at :1116:** take snapshot `'R'` on the first Ready and `'T'` 10 s later.
- **In `SwBatEvtUsbcTimer`, every 4th tick:** if `PadApplySeq` has changed, call `SwBatXuOverride(); SwBatXuSnap(L'A');`.
- **Never** change the port role, ID or VBUS at runtime.
- **To undo:** delete the knobs and cold boot.

## 3. switchbattery v31 review

**What changed from v30.** Only the forced-resend additions: `HUB_FORCE_DELAY_MS`, the two knobs, `DockReadyAt`, the block at :1121–1139, its traces and the version number. `bm92_dock.h` is identical.

**HubOn/PD/DP sequence (knobs 0).** No step in this sequence touches the USB pads.

1. Pick the 15 V PDO and request it (`0x0707`).
2. Contract.
3. Data-role swap only if the Switch is UFP (`0x1818`).
4. Discover Identity.
5. Enter Nintendo mode.
6. DP enter (`0x3131` + 100 ms).
7. DP configure (`0x3636`).
8. Query.
9. LED.
10. Wait 500 ms, then HubOn (if busy, retry every 250 ms, up to 10 times).
11. Ready, which requires the Switch to be DFP (bm92_dock.h:296–297). At Ready, `SwBatConfigureSink` only sets up the charger; its role swap (:474–493) can't happen because Ready already requires DFP.

The 500 ms polling adds delay but no hazard. The only difference from L4T is that L4T turns host mode on after HubOn, and the steady-state root-hub restart failure argues against that mattering.

**Paths that could still turn the hub off, with both knobs at 0.** None is indicated by the current snapshot.

- **Sink→host flip, :1421–1433:** a single bad charger-status sample tears the dock down (ExitDp → exit Nintendo mode → hub off). The comment says this is debounced; the code isn't.
  - If the bad status persists for 3 polls, the host branch (:1345–1359) turns on the Switch's own 5 V boost and VBUS switches while the dock may still be supplying 15 V. That is a hardware hazard.
- **Faults at Ready, bm92_dock.h:288/295/297:** Failed → 5 s → stop → restart. If DP is still enabled at restart, the adopt path (:136–147) declares Ready without ever sending HubOn.
- **Driver cleanup, :1948–1961:** a driver update, disable or restart while docked tears the dock down. It's effectively a software dock replug, so install drivers and then cold boot.
- **Charger input loss for 2+ polls, :1364–1376:** tears the dock down; this one is legitimate.

**Trace values.** `DockHubResend=2`, `DockHubResendCount=2`, `DockHubResendForce=1` and `PdResets=1` are stale (V5). `DockPhase=10` with `DockNintendo=1` and `DockHubReady=1` means one clean handshake, if fresh; 2C proves it either way.

**Suggested line-level fixes:**

- **F1.** In `SwBatUsbcStart` after :1484, set every per-boot trace to `0xFFFFFFFF`, add a `BootSeq` counter, and record the start time in ms.
- **F2.** In the phase-change block at :1085, add `DockPhaseMs`. At Ready, write the system time (`KeQuerySystemTimePrecise`, low/high halves) so it can be lined up with the USB trace.
- **F3.**
  - :1313 becomes `HostSeen = Inserted && !PartnerPower && !(S1 & BM_SPDSNK);` (an active sink contract means the dock is supplying power).
  - :1422 becomes a real debounce: `Dev->HostStreak = HostSeen ? Dev->HostStreak + 1 : 0; if (Inserted && Dev->HostStreak >= USBC_STREAK) {`.
- **F4.** For hub testing, use `AdoptInheritedDp=0`. A failing boot that shows `DockAdoptInherited=1` never sent HubOn.
- **F5.** Remove the resend blocks at :1102–1115 and :1121–1139 from the next build. They are harmless while off.

**Could the forced HubResend tests have left the hub in a bad state across boots? No:**

- HubOn is the same VDM every normal boot sends.
- The dock had a full AC power cycle after those tests.
- Windows keeps no per-port failure state across boots.
- The registry only holds the knobs (now 0) and trace values.

## 4. Dock hardware vs. Switch/Windows

Every test below is a powered-off insert followed by a cold boot. No hot-plug, no OTG or Bluetooth.

| Test | If the dock's USB works | If it fails |
|---|---|---|
| HOS docked: "Wired connection" appears under System Settings → Internet (the OLED dock's LAN sits behind the hub; no need to go online), or a wired Pro Controller / USB keyboard works | Dock hub, plug, Switch port and D+/D− lines are fine. The cause is the UEFI/Windows configuration (hypothesis 1). | Hardware (hypothesis 2). Stop software work. |
| L4T docked: `lsusb -t` shows the 057e hub at 480M with devices behind it | Same as above, plus the golden values (2D) | `error -71/-110` or a 12M hub means a marginal channel or hardware |
| Another official dock, Windows | The original dock or its channel is marginal | Switch side (configuration or the Switch's port) |

Safety notes:

- Use only official Nintendo docks and AC adapters; third-party docks have damaged Switch PD/charger chips.
- In HOS, turn auto-update off and don't accept system updates. If a dock update prompt appears, record it, because it changes the dock and confuses the comparison.
- In L4T, only do reads unless you choose the A/B test.
- After an HOS/L4T session, do your full dock power cycle before going back to Windows tests, or check `DockAdoptInherited`.

## 5. Evidence gaps, in order of value

1. Does the dock's USB work on this unit outside Windows? (§4)
2. L4T reference pad values versus UEFI's, and this chip's fuse and HIDREV values. (2D, 2B)
3. Speed and failure mode of the failing attach. (2C trace; 2F port 5 status; E1 `Prot_xx` for the past)
4. When the hub last enumerated, and under which build. (E1, E2, E4)
5. A switchbattery timeline from this boot. (E6, 2C, F1/F2)
6. Boot type and XFW0 driver state. (E5)

## 6. Plan

1. **Today, no reboot:** run E1–E6.
   - If the phantom hub's last arrival was under the current `XuPads`, do step 4 next.
2. **One handheld boot:** UEFI Shell dump (2B).
   - **Success:** the file contains the fuse, HIDREV and pad values.
3. **One docked cold boot:** trace plus fresh values (2C), then the steady-state re-enumeration.
   - **Branch:** if the trace shows a disconnect in the middle of enumeration, or `UsbcChanges`/`UsbcSinkToHost` changes, fix F3 first.
4. **One docked boot:** HOS check.
   - **Stop all software work if it fails:** try a second official dock and clean/inspect the connectors with the Switch off.
5. **One docked boot:** L4T golden dump (2D), plus the optional A/B test.
   - If the values differ, go to step 6.
   - **Stop pad work if they match** and the hub works in L4T. Then test L4T's ordering in Windows: keep the ID override floating until HubOn is acknowledged, then ground it. This needs a small switchbattery change to 0xC60.
6. **Fix:** confirm through 2F runtime overrides, or go straight to one U15 image carrying the L4T value(s) (2E).
   - **Success:** the hub enumerates at high speed (`Prot_01/02`, port 5 speed = 3); a mouse, a USB stick and the LAN work through it; 3 consecutive cold boots plus one steady-state re-enumeration pass; display, SD and Wi-Fi are unchanged.
   - **Stop pad work** after two data-driven variants fail.
7. **Next switchbattery build regardless of the above:** F1–F3.

**Dead ends — don't spend more time on:**

- more HubOn resend variants or delays;
- repeated root-hub restarts;
- selective-suspend, usbflags or power-policy tweaks;
- PD chip reset experiments;
- more dock power-cycle or HDMI permutations;
- blind UEFI squelch rebuilds;
- re-enabling `DpAltModeDxe`.