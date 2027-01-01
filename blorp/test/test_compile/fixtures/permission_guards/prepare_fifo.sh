#!/bin/sh
# Rebuilds the directory in $1 that denied_fifo_never_opens.brp is given: a
# FIFO with no writer, which blocks whoever opens it to read.
set -eu

root=$1
rm -rf "$root"
mkdir -p "$root"
mkfifo "$root/pipe"
