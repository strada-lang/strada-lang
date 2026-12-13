#!/usr/bin/env python3
"""Minimal GDB bridge delegating StradaValue formatting to libstrada_dbg.so (Strada)."""

import ctypes, os, gdb

READ_CB = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_int, ctypes.POINTER(ctypes.c_ubyte))
_LIB = None
_OFFSET_CACHE = {}


def _load_lib():
    global _LIB
    if _LIB is not None:
        return _LIB
    d = os.path.dirname(os.path.abspath(__file__))
    for name in ("libstrada_dbg.so", "libstrada_dbg.dylib"):
        p = os.path.join(d, name)
        if os.path.isfile(p):
            lib = ctypes.CDLL(p)
            lib.strada_dbg_format_value.argtypes = [
                ctypes.c_uint64, ctypes.c_int, ctypes.c_int,
                ctypes.POINTER(ctypes.c_int), ctypes.c_int,
                ctypes.c_int, ctypes.c_int, READ_CB, ctypes.c_void_p,
                ctypes.c_char_p, ctypes.c_int,
            ]
            lib.strada_dbg_format_value.restype = ctypes.c_int
            _LIB = lib
            return lib
    raise RuntimeError("libstrada_dbg.so not found in %s" % d)


def _foff(t, name, fallback):
    if t is None:
        return fallback
    try:
        for f in t.fields():
            if f.name == name and getattr(f, "bitpos", None) is not None:
                return f.bitpos // 8
    except Exception:
        pass
    return fallback


def _lookup_t(name):
    for cand in (name, "struct " + name):
        try:
            return gdb.lookup_type(cand)
        except Exception:
            pass
    return None


def _get_offsets():
    try:
        psize = gdb.lookup_type("void").pointer().sizeof or 8
    except Exception:
        psize = 8
    try:
        be = 1 if "big endian" in gdb.execute("show endian", to_string=True).lower() else 0
    except Exception:
        be = 0
    key = (psize, be)
    if key in _OFFSET_CACHE:
        return _OFFSET_CACHE[key]
    sv, ar, ha = _lookup_t("StradaValue"), _lookup_t("StradaArray"), _lookup_t("StradaHash")
    en, st = _lookup_t("StradaHashEntry"), _lookup_t("StradaString")
    me, cl = _lookup_t("StradaMetadata"), _lookup_t("StradaClosure")
    esz = en.sizeof if (en is not None and en.sizeof > 0) else (psize * 2 + 8)
    arr = (ctypes.c_int * 20)(
        _foff(sv, "type", 0), _foff(sv, "flags", 2), _foff(sv, "value", 8),
        _foff(sv, "struct_size", 8 + psize), _foff(sv, "meta", 8 + psize * 2),
        _foff(ar, "elements", 0), _foff(ar, "size", psize), _foff(ar, "head", psize * 3 + 4),
        _foff(ha, "entries", 0), _foff(ha, "num_entries", psize * 3), _foff(ha, "next_slot", psize * 5),
        esz, _foff(en, "key", 0), _foff(en, "value", psize),
        _foff(st, "len", 8), _foff(st, "data", 12),
        _foff(me, "struct_name", 0), _foff(me, "blessed_package", psize),
        _foff(cl, "param_count", psize), _foff(cl, "capture_count", psize + 4),
    )
    _OFFSET_CACHE[key] = (psize, be, arr)
    return _OFFSET_CACHE[key]


def format_strada_value(inf, addr, max_depth=4, max_items=16):
    lib = _load_lib()
    psize, be, off_arr = _get_offsets()
    buf = ctypes.create_string_buffer(8192)

    @READ_CB
    def _reader(_ud, raddr, rlen, rbuf):
        try:
            mem = bytes(inf.read_memory(raddr, rlen))
            if len(mem) < rlen:
                return 0
            ctypes.memmove(rbuf, mem, rlen)
            return 1
        except Exception:
            return 0

    lib.strada_dbg_format_value(addr, psize, be, off_arr, 20, max_depth, max_items, _reader, None, buf, len(buf))
    return buf.value.decode("utf-8", errors="replace")


def _val_addr(val):
    t = val.type.strip_typedefs()
    if t.code == gdb.TYPE_CODE_PTR:
        return int(val)
    return int(val.address) if val.address else 0


class StradaValuePrinter:
    def __init__(self, val):
        self.val = val

    def to_string(self):
        return format_strada_value(gdb.selected_inferior(), _val_addr(self.val), 4, 16)


def _lookup_printer(val):
    t = val.type.strip_typedefs()
    tgt = t.target().strip_typedefs() if t.code == gdb.TYPE_CODE_PTR else t
    if tgt.tag == "StradaValue" or str(tgt) == "StradaValue":
        return StradaValuePrinter(val)
    return None


class StradaDumpCmd(gdb.Command):
    def __init__(self):
        super().__init__("strada-dump", gdb.COMMAND_DATA)

    def invoke(self, arg, _tty):
        raw = arg.strip()
        if not raw:
            print("Usage: strada-dump <var_or_expr>")
            return
        name = raw[1:] if raw[0] in "$@%" else raw
        val = None
        for cand in (name, "v_" + name):
            try:
                val = gdb.parse_and_eval(cand)
                break
            except Exception:
                pass
        if val is None:
            print("Variable not found: %s" % raw)
            return
        print(format_strada_value(gdb.selected_inferior(), _val_addr(val), 6, 64))


class StradaLocalsCmd(gdb.Command):
    def __init__(self):
        super().__init__("strada-locals", gdb.COMMAND_DATA)

    def invoke(self, _arg, _tty):
        inf, frame = gdb.selected_inferior(), gdb.selected_frame()
        block, seen = frame.block(), set()
        while block and not block.is_global:
            for sym in block:
                if not (sym.is_argument or sym.is_variable) or sym.name in seen or sym.name.startswith("__") or sym.name in ("_argc", "_argv"):
                    continue
                seen.add(sym.name)
                val = sym.value(frame)
                tn = str(val.type)
                s = format_strada_value(inf, _val_addr(val), 3, 16) if "StradaValue" in tn else str(val)
                print("(%s) %s = %s" % (tn, sym.name, s))
            block = block.superblock


gdb.pretty_printers.append(_lookup_printer)
StradaDumpCmd()
StradaLocalsCmd()
