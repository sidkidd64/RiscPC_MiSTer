#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Use a clean build directory and the framework revision pinned in the workflow.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
template=${1:?pass the path to the Template_MiSTer checkout}
dest=${2:?pass a new output directory}
mkdir "$dest" "$dest/rtl"
cp -R "$template/sys" "$template/LICENSE" "$dest/"
cp -R "$template/rtl/pll" "$template/rtl/pll.v" "$template/rtl/pll.qip" "$dest/rtl/"
cp "$template/Template.qsf" "$dest/Icebird.qsf"
cp "$template/Template.sdc" "$dest/Icebird.sdc"
cp "$src"/{Icebird.qpf,Icebird.sv,files.qip} "$dest/"
cp "$src"/rtl/{icebird_video,icebird_link}.sv "$dest/rtl/"
cd "$dest"
# sys/pll_q17.qip already includes rtl/pll.qip. Only change the core PLL.
pll=rtl/pll/pll_0002.v
grep -Fq 'output_clock_frequency0("20.000000 MHz")' "$pll"
sed -i 's/20\.000000 MHz/25.200000 MHz/' "$pll"
grep -Fq 'output_clock_frequency0("25.200000 MHz")' "$pll"
python3 "$src/card.py"
