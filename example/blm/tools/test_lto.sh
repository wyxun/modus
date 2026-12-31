#!/bin/sh
# Compare size with the same profile used for the ordinary build.
set -eu
cd "$(dirname "$0")/.."
make check-size CHIP=at32f4
make check-size CHIP=at32f4 ARM_OPT="-Oz -flto"
