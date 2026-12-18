#!/bin/bash
set -e
cd /home/builder/build/edk2
export WORKSPACE=$PWD
export PACKAGES_PATH=$PWD
export EDK_TOOLS_PATH=$PWD/BaseTools
export PYTHON_COMMAND=python3
export GCC5_AARCH64_PREFIX=aarch64-linux-gnu-
source edksetup.sh BaseTools
echo "PATH=$PATH"
which build
build -n 4 -a AARCH64 -b RELEASE -t GCC5 -p NintendoSwitchPkg/NintendoSwitch.dsc > /home/builder/uefi-build.log 2>&1
rc=$?
echo "uefi_rc=$rc"
tail -25 /home/builder/uefi-build.log
