#!/bin/sh
# SPDX-License-Identifier: MIT
# Build and run all pure-C unit tests for CHOIR-1 with strict float-only warnings.
set -e
cd "$(dirname "$0")/.."
mkdir -p tests/bin tests/out

CFLAGS="-std=c99 -O2 -ffp-contract=off -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion -Iapp -Ibase/include"

echo "=== harmonizer ==="
gcc $CFLAGS app/harmonizer.c tests/test_harmonizer.c -o tests/bin/test_harmonizer
./tests/bin/test_harmonizer

echo "=== choir_dsp ==="
gcc $CFLAGS app/choir_dsp.c app/vocoder.c tests/test_dsp.c -lm -o tests/bin/test_dsp
./tests/bin/test_dsp

echo "=== vocoder ==="
gcc $CFLAGS app/vocoder.c tests/test_vocoder.c -lm -o tests/bin/test_vocoder
./tests/bin/test_vocoder

echo "=== mouth_gfx ==="
gcc $CFLAGS app/mouth_gfx.c tests/test_mouth.c -lm -o tests/bin/test_mouth
./tests/bin/test_mouth

echo "=== seq ==="
gcc $CFLAGS app/seq.c tests/test_seq.c -o tests/bin/test_seq
./tests/bin/test_seq

echo "=== render_demo ==="
gcc $CFLAGS app/harmonizer.c app/choir_dsp.c app/vocoder.c tests/render_demo.c -o tests/bin/render_demo
./tests/bin/render_demo tests/out/choir_demo.wav

echo "=== ALL UNIT TESTS OK ==="
