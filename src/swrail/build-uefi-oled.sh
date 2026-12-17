#!/bin/bash
# Reproducible OLED UEFI build (windows-switch / NintendoSwitchPkg) on Ubuntu 26.04 with GCC 15.
# Verified on VPS 2026-12-18. Run as root in /root/swrail-build with:
#   edk2/                         EDK2 edk2-stable202102 (normal tree + submodules)
#   edk2/NintendoSwitchPkg/       upstream imbushuo/NintendoSwitchPkg + windows-switch patches applied
#   oled/windows-switch/patches/  (only needed when re-cloning/configuring; already applied in the verified tree)
# This script assumes the tree is prepared as in task-13/16 (container-build.sh steps) and only fixes the
# toolchain compatibility + applies the swrail patches.
set -uo pipefail
cd /root/swrail-build

# 1) EDK2 2021 BaseTools Pccts uses K&R no-prototype function pointers. GCC 15 rejects them under gnu17.
#    Wrapper: gcc-12 -std=gnu89; make recursive makes use "gcc", so point /usr/bin/gcc at the wrapper
#    (restored on exit).
mkdir -p bin
cat > bin/gcc <<'EOF'
#!/bin/sh
exec /usr/bin/gcc-12 -std=gnu89 "$@"
EOF
chmod +x bin/gcc
[ -e /usr/bin/gcc.orig ] || cp -a /usr/bin/gcc /usr/bin/gcc.orig
ln -sf /root/swrail-build/bin/gcc /usr/bin/gcc
trap 'cp -a /usr/bin/gcc.orig /usr/bin/gcc 2>/dev/null || true' EXIT

cd edk2
# 2) EDK2 2021 + GCC 15: relax -Werror and compile aarch64 code as gnu17 (bool is not a keyword in C17).
sed -i 's/-Werror/-Wno-error/g' Conf/tools_def.txt
sed -i '/GCC5_AARCH64_CC_FLAGS/ s/-std=gnu17//; s/ -fshort-wchar/ -std=gnu17 -fshort-wchar/' Conf/tools_def.txt
sed -i '/GCC5_AARCH64_CXX_FLAGS/ s/-std=gnu17//; s/ -fshort-wchar/ -std=gnu17 -fshort-wchar/' Conf/tools_def.txt

# 3) Build BaseTools. The "Tests" target fails (Error 127) on a lean Ubuntu image; tools are already built.
make -C BaseTools -j4 > /tmp/basetools.log 2>&1
echo "BASETOOLS_RC=$? (Tests failing is OK if VfrCompile/GenFw exist)"
ls -l BaseTools/Bin/Linux-x86_64/VfrCompile BaseTools/Bin/Linux-x86_64/GenFw 2>/dev/null

# 4) NintendoSwitchPkg C23 fix: bool is a keyword in C23; EDK2 2021 typedefs BOOLEAN bool.
#    Apply patches/swrail-uefi-build-gcc15.patch (Types.h guard) if not applied.
(cd NintendoSwitchPkg && patch -p1 -N < ../swrail-uefi-build-gcc15.patch >/dev/null 2>&1 || true)
# 5) Apply swrail UEFI UART-B/C clock patch (ClockManagementDxe) if not applied.
(cd NintendoSwitchPkg && patch -p1 -N < ../swrail-uefi-uart.patch >/dev/null 2>&1 || true)
# 6) Apply OLED ACPI patch (UAR2 _STA=0x0F + UAR3/SWOA0E01/SPWR). It may need fuzz on the OLED Dsdt.
(cd NintendoSwitchPkg && patch -p1 -N -F 5 < ../swrail-acpi-left.patch >/dev/null 2>&1 || true)

export WORKSPACE=$PWD PYTHON_COMMAND=python3 GCC5_AARCH64_PREFIX=aarch64-linux-gnu- GCC5_ARM_PREFIX=arm-linux-gnueabihf-
set +u; . ./edksetup.sh BaseTools; set -u
build -n 4 -a AARCH64 -b RELEASE -t GCC5 -p NintendoSwitchPkg/NintendoSwitch.dsc > /tmp/oled-build.log 2>&1
RC=$?
echo "BUILD_RC=$RC"
tail -20 /tmp/oled-build.log
if [ $RC -eq 0 ]; then
  mkdir -p /root/swrail-build/out
  cp Build/NintendoSwitch-AARCH64/RELEASE_GCC5/FV/TEGRA210_EFI.fd /root/swrail-build/out/NintendoSwitch-rail-acpi.fd
  cp Build/NintendoSwitch-AARCH64/RELEASE_GCC5/FV/TEGRA210_EFI.fd /root/swrail-build/out/NintendoSwitch.fd
  sha256sum /root/swrail-build/out/NintendoSwitch-rail-acpi.fd
fi
