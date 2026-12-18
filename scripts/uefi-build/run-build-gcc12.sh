#!/bin/bash
cd /home/builder/build/edk2
export WORKSPACE=$PWD
export PACKAGES_PATH=$PWD
export EDK_TOOLS_PATH=$PWD/BaseTools
export PYTHON_COMMAND=python3
export GCC5_AARCH64_PREFIX=/home/builder/gcc12/aarch64-linux-gnu-
source edksetup.sh BaseTools >/home/builder/edksetup-gcc12.log 2>&1
rm -rf Build/NintendoSwitch-AARCH64
exec build -n 4 -a AARCH64 -b DEBUG -t GCC5 -p NintendoSwitchPkg/NintendoSwitch.dsc > /home/builder/uefi-build-gcc12.log 2>&1
