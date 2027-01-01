# Sourced by t/late_read_matrix/run.sh and t/operand_order_matrix/run.sh:
# builds and runs their generated programs side by side.
# Needs ROOT (the tree) and W (the directory with the programs).

# matrix_one PROGRAM VARIANT: the output of W/PROGRAM.strada goes to
# W/PROGRAM.VARIANT. Variants: g0 / g2 compiled at -O0 / -O2, cl with clang,
# vm / vmn in the VM with and without JIT. W/PROGRAM.VARIANT.nobuild is there
# when it did not compile (messages in W/PROGRAM.VARIANT.build).
matrix_one() {
    local b="$W/$1" v=$2 src="$W/$1.strada" opt=-O0 cc=${CC:-}
    rm -f "$b.$v" "$b.$v.nobuild"
    case $v in
    vm)  "$ROOT/interpreter/strada-interp" "$src" > "$b.$v" 2>&1; return 0 ;;
    vmn) "$ROOT/interpreter/strada-interp" --no-jit "$src" > "$b.$v" 2>&1; return 0 ;;
    g2)  opt=-O2 ;;
    cl)  # the driver's scratch files are named after source and -O level, not
         # the compiler: a source of its own keeps this build apart from g0's
         cc=clang; cp "$src" "${b}_cl.strada"; src="${b}_cl.strada" ;;
    esac
    if env ${cc:+CC="$cc"} "$ROOT/strada" $opt -o "$b.$v.bin" "$src" > "$b.$v.build" 2>&1; then
        "$b.$v.bin" > "$b.$v" 2>&1
        rm -f "$b.$v.bin"
    else
        : > "$b.$v.nobuild"
    fi
    return 0
}

# matrix_jobs N: runs the "PROGRAM VARIANT" lines of standard input, N at a time
matrix_jobs() {
    export -f matrix_one
    export ROOT W
    xargs -P "$1" -L 1 bash -c 'matrix_one "$1" "$2"' matrix
}
