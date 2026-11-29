#!/usr/bin/env bash
# Recreates the seven test frames exactly as the assignment specifies.
# bash's builtin printf understands \xNN (dash's does not, hence bash).
set -eu
cd "$(dirname "$0")"
printf 'RBSC\x01\x12\x00\x00\x00\x00\x00\x00'   > good.bin
printf 'RBSD\x01\x12\x00\x00\x00\x00\x00\x00'   > badmagic.bin
printf 'RBSC\x02\x12\x00\x00\x00\x00\x00\x00'   > badversion.bin
printf 'RBSC\x01\x11\x00\x00\x00\x01\x00\x01'   > huge.bin
printf 'RBSC\x01\x11\x00\x00\xff\xff\xff\xff'   > evil.bin
printf 'RBSC\x01\x11\x00\x00\x00\x00\x00\x04ab' > trunc.bin
printf 'RBSC\x01\x7f\x00\x00\x00\x00\x00\x00'   > unknown.bin
