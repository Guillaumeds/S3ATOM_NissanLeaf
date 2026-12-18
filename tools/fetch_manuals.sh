#!/usr/bin/env bash
# Download the Leaf owner's manuals and logger datasheets listed in docs/reference/README.md into
# docs/reference/pdf/ (git-ignored: the repo is public and the manuals are Nissan's copyright).
# Usage: tools/fetch_manuals.sh
set -u
cd "$(dirname "$0")/.." || exit 1
out=docs/reference/pdf
mkdir -p "$out"
get() {
  if [ -s "$out/$1" ]; then echo "have $1"; return; fi
  if curl -fsSL --retry 2 -m 300 -o "$out/$1" "$2"; then echo "got  $1"; else echo "FAIL $1  ($2)"; rm -f "$out/$1"; fi
}
get leaf-2011-owner-manual-revised.pdf https://www.nissan-techinfo.com/refgh0v/og/leaf/2011-nissan-leaf.pdf
get leaf-2011-owner-manual.pdf https://www.ltrr.arizona.edu/~katie/kt/misc/Leaf/Manuals/2011-leaf-owner-manual.pdf
get leaf-2011-quick-reference.pdf https://www.ltrr.arizona.edu/~katie/kt/misc/Leaf/Manuals/2011-leaf-quick-reference-guide.pdf
get leaf-2011-navigation-manual.pdf https://www.ltrr.arizona.edu/~katie/kt/misc/Leaf/Manuals/2011-leaf-navigation-manual.pdf
get leaf-2012-owner-manual.pdf http://large.stanford.edu/courses/2012/ph240/landreman1/docs/2012-Nissan-LEAF.pdf
get leaf-2013-owner-manual.pdf https://owners.nissanusa.com/content/techpub/ManualsAndGuides/LEAF/2013/2013-LEAF-owner-manual.pdf
get cores3-se-schematic.pdf https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/498/Sch_M5_CoreS3_SE_v1.0.pdf
get unit-can-schematic.pdf https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/586/SCH_UNIT_ISOCAN_v1.1.pdf
get ca-is3050g.pdf https://m5stack.oss-cn-shenzhen.aliyuncs.com/resource/docs/datasheet/unit/CA-IS3050G.pdf
get gps-casic-protocol.pdf https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1173/CASIC_Multi-mode_Satellite_Navigation_Receiver_Protocol_Specification.pdf
get din-base-schematic.pdf https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/559/SCH_DinBase_V1.1.pdf
if [ -d "$out/leaf_can_bus_messages" ]; then git -C "$out/leaf_can_bus_messages" pull -q; else
  git clone -q --depth 1 https://github.com/dalathegreat/leaf_can_bus_messages "$out/leaf_can_bus_messages" && echo "got  leaf_can_bus_messages (GPL-3.0)"; fi
