#!/bin/bash
# gcc for the simulator, called by compile_ref_soft.py with the board's machine options
args=()
for a in "$@"; do case $a in -march=*|-mabi=*|-msmall-data-limit=*) ;; *) args+=("$a") ;; esac; done
exec gcc $SIM_CFLAGS "${args[@]}"
