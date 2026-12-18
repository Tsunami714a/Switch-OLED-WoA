# -*- coding: utf-8 -*-
# switchbattery 1.0.0.31 (test build on top of 1.0.0.30):
#   Opt-in post-Ready HubOn resend without waiting for an HPD rising edge.
#   Registry: HubResendForce=1, HubResendForceMax=1 (default 1, cap 4).
#   One or more HubOn VDMs are sent HUB_FORCE_DELAY_MS after Dock Ready.
# Base: F:\switch-woa\build\switchbatt-30-pkg (left untouched).
# Output: F:\switch-woa\build\switchbatt-31-pkg.
from pathlib import Path
import shutil

base = Path(r"F:\switch-woa\build\switchbatt-30-pkg")
out = Path(r"F:\switch-woa\build\switchbatt-31-pkg")
out.mkdir(parents=True, exist_ok=True)
for name in ("bm92_dock.h", "switchbattery.cdf", "switchbattery.inf"):
    shutil.copy2(base / name, out / name)

c = out / "switchbattery.c"
s = (base / "switchbattery.c").read_text(encoding="utf-8")

old = "#define PD_UP_FRESH_MS          10000u\n"
new = ("#define PD_UP_FRESH_MS          10000u\n"
       "/* 1.0.0.31 test: wait this long after Dock Ready before a forced HubOn resend. */\n"
       "#define HUB_FORCE_DELAY_MS      3000u\n")
assert old in s; s = s.replace(old, new, 1)

old = "    ULONGLONG LastPdOkTick;                     /* 1.0.0.30 B8: ms of last successful PD read */\n"
new = old + ("    /* 1.0.0.31 test: opt-in post-Ready HubOn resend independent of HPD */\n"
             "    BOOLEAN HubResendForce;\n"
             "    ULONG HubForceMax, HubForceResent;\n"
             "    ULONGLONG DockReadyAt;\n")
assert old in s; s = s.replace(old, new, 1)

old = """    Dev->HubResendMax = SwBatRegGet(L"HubResendMax", 2);
    if (Dev->HubResendMax > 8) {
        Dev->HubResendMax = 8;
    }
"""
new = old + """    Dev->HubResendForce = SwBatRegGet(L"HubResendForce", 0) != 0;
    Dev->HubForceMax = SwBatRegGet(L"HubResendForceMax", 1);
    if (Dev->HubForceMax > 4) {
        Dev->HubForceMax = 4;
    }
    Dev->HubForceResent = 0;
    Dev->DockReadyAt = 0;
"""
assert old in s; s = s.replace(old, new, 1)

old = """    SwBatTrace(L"HubResendEnabled", Dev->HubResendEnabled ? 1u : 0u);
    SwBatTrace(L"HubResendMax", Dev->HubResendMax);
"""
new = old + """    SwBatTrace(L"HubResendForceEnabled", Dev->HubResendForce ? 1u : 0u);
    SwBatTrace(L"HubResendForceMax", Dev->HubForceMax);
"""
assert old in s; s = s.replace(old, new, 1)

old = """        SwBatTrace(L"DockHubResendCount", Dev->DockResendCount);
    }
    if (Dev->Dock.configured) {
"""
new = """        SwBatTrace(L"DockHubResendCount", Dev->DockResendCount);
    }
    if (Dev->Dock.phase == SwDockReady) {
        if (Dev->DockReadyAt == 0) Dev->DockReadyAt = Now;
    } else {
        Dev->DockReadyAt = 0;
    }
    /* 1.0.0.31 test: resend HubOn after Ready even without an HPD edge.
     * HubResend above is gated by HPD bit7, which never rises on this dock;
     * this opt-in path is bounded by HubResendForceMax and DockResendCount. */
    if (Dev->Dock.phase == SwDockReady && Dev->HubResendForce && Dev->DpAllowed &&
        Dev->Usbc == UsbcSink && Dev->Dock.configured && !Dev->Dock.old_hub &&
        !Dev->Dock.resending && Dev->HubForceResent < Dev->HubForceMax &&
        Dev->DockReadyAt != 0 && Now >= Dev->DockReadyAt + HUB_FORCE_DELAY_MS) {
        Dev->Dock.resending = 1;
        Dev->Dock.retries = 0;
        Dev->Dock.phase = SwDockHubDelay;
        Dev->Dock.not_before = Now + 100;
        Dev->Dock.deadline = Now + 5000;
        Dev->DockResendCount++;
        Dev->HubForceResent++;
        Dev->DockReadyAt = 0;
        SwBatTrace(L"DockHubResendForce", Dev->HubForceResent);
        SwBatTrace(L"DockHubResendCount", Dev->DockResendCount);
        SwBatTrace(L"DockHubResend", ++Dev->DockResends);
    }
    if (Dev->Dock.configured) {
"""
assert old in s; s = s.replace(old, new, 1)

old = 'SwBatTrace(L"DriverVersion", 30);'
assert old in s; s = s.replace(old, 'SwBatTrace(L"DriverVersion", 31);', 1)
c.write_text(s, encoding="utf-8")

inf = out / "switchbattery.inf"
t = inf.read_text(encoding="utf-8")
assert "1.0.0.30" in t
t = t.replace("1.0.0.30", "1.0.0.31")
inf.write_text(t, encoding="utf-8")
print("patch-sb31: ok")
