#!/bin/sh
# Run the receiver in memory. No serial port is opened.
set -eu
cd "$(dirname "$0")/.."
make test CHIP=at32f4
make test CHIP=stm32g4
