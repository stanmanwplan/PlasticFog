#!/bin/bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

set -e
cp build/pf_App        app/
cp build/pf_RegService reg/
cp build/pf_OvrService ovr/
cp build/pf_RmpService rmp/
for d in sub1 sub2 sub3; do cp build/pf_SubService "$d"/; done
echo "Service binaries refreshed from build/"
