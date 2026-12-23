#!/bin/sh
# SPDX-License-Identifier: MIT
# Build and run the fm1-base host simulator verification script + screenshot montage.
set -e
cd "$(dirname "$0")/.."
mkdir -p tests/out

./build.sh --host
./app/build/host/voxborg_host tests/sim_all.txt tests/out
./app/build/host/voxborg_host tests/sim_seq.txt tests/out

python3 - <<'EOF'
from PIL import Image
names = [
    "sim_idle",
    "sim_sing_soft",
    "sim_sing_stretch",
    "sim_vowel_bar",
    "sim_hud_harmony",
    "sim_hud_space",
    "sim_quartet_poly",
]
imgs = [Image.open(f"tests/out/{n}.png") for n in names]
cols = 4
rows = (len(imgs) + cols - 1) // cols
sheet = Image.new("RGB", (cols * 240, rows * 240), (12, 12, 16))
for i, im in enumerate(imgs):
    sheet.paste(im, ((i % cols) * 240, (i // cols) * 240))
sheet.save("tests/out/sim_sheet.png")
EOF

echo "=== HOST SIMULATOR TESTS OK ==="
