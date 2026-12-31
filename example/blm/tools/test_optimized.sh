#!/bin/sh
# Check the two optimized images without a probe.
set -eu
cd "$(dirname "$0")/.."
make arm-check
