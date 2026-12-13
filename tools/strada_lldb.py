#!/usr/bin/env python3
"""Minimal LLDB bridge delegating StradaValue formatting to libstrada_dbg.so (Strada)."""

import ctypes, os, re, lldb

READ_CB = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_int, ctypes.POINTER(ctypes.c_ubyte))
_LIB = None
_LAYOUT_CACHE = {}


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
    if not t or not t.IsValid():
        return fallback
    for i in range(t.GetNumberOfFields()):
        f = t.GetFieldAtIndex(i)
        if f and f.IsValid() and f.GetName() == name:
            return f.GetOffsetInBytes()
    return fallback


def _get_offsets(target):
    psize = target.GetAddressByteSize() or 8
    be = 1 if target.GetByteOrder() == lldb.eByteOrderBig else 0
    key = (target.GetExecutable().GetFilename() or "default", psize, be)
    if key in _LAYOUT_CACHE:
        return _LAYOUT_CACHE[key]
    sv = target.FindFirstType("StradaValue")
    ar = target.FindFirstType("StradaArray")
    ha = target.FindFirstType("StradaHash")
    en = target.FindFirstType("StradaHashEntry")
    st = target.FindFirstType("StradaString")
    me = target.FindFirstType("StradaMetadata")
    cl = target.FindFirstType("StradaClosure")
    esz = en.GetByteSize() if (en and en.IsValid() and en.GetByteSize() > 0) else (psize * 2 + 8)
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
    _LAYOUT_CACHE[key] = (psize, be, arr)
    return _LAYOUT_CACHE[key]


def format_strada_value(process, target, addr, max_depth=4, max_items=16):
    lib = _load_lib()
    psize, be, off_arr = _get_offsets(target)
    buf = ctypes.create_string_buffer(8192)

    @READ_CB
    def _reader(_ud, raddr, rlen, rbuf):
        err = lldb.SBError()
        data = process.ReadMemory(raddr, rlen, err)
        if err.Fail() or data is None or len(data) < rlen:
            return 0
        ctypes.memmove(rbuf, data, rlen)
        return 1

    lib.strada_dbg_format_value(addr, psize, be, off_arr, 20, max_depth, max_items, _reader, None, buf, len(buf))
    return buf.value.decode("utf-8", errors="replace")


def _val_addr(v):
    return v.GetValueAsUnsigned(0) if v.TypeIsPointerType() else v.AddressOf().GetValueAsUnsigned(0)


def strada_value_summary(valobj, _dict):
    try:
        if not valobj or not valobj.IsValid():
            return "undef"
        target = valobj.GetTarget()
        process = target.GetProcess() if target else None
        if not process or not process.IsValid():
            return ""
        return format_strada_value(process, target, _val_addr(valobj), 4, 16)
    except Exception as exc:
        return "<strada error: %s>" % exc


def cmd_strada_dump(debugger, command, result, _dict):
    raw = command.strip()
    if not raw:
        result.SetError("Usage: strada-dump <var_or_expr>")
        return
    target = debugger.GetSelectedTarget()
    process = target.GetProcess() if target else None
    frame = process.GetSelectedThread().GetSelectedFrame() if (process and process.GetSelectedThread()) else None
    if not frame or not frame.IsValid():
        result.SetError("No active stack frame.")
        return
    name = raw[1:] if raw[0] in "$@%" else raw
    v = frame.FindVariable(name) or frame.FindVariable("v_" + name)
    if (not v or not v.IsValid()) and re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", name):
        v = frame.EvaluateExpression(name)
    elif not v or not v.IsValid():
        v = frame.EvaluateExpression(raw)
    if not v or not v.IsValid():
        result.SetError("Variable not found: %s" % raw)
        return
    result.AppendMessage(format_strada_value(process, target, _val_addr(v), 6, 64))


def cmd_strada_locals(debugger, _cmd, result, _dict):
    target = debugger.GetSelectedTarget()
    process = target.GetProcess() if target else None
    frame = process.GetSelectedThread().GetSelectedFrame() if (process and process.GetSelectedThread()) else None
    if not frame or not frame.IsValid():
        result.SetError("No active stack frame.")
        return
    vals = frame.GetVariables(True, True, False, True)
    for i in range(vals.GetSize()):
        v = vals.GetValueAtIndex(i)
        if not v or not v.IsValid():
            continue
        nm = v.GetName() or ""
        if nm.startswith("__") or nm in ("_argc", "_argv"):
            continue
        tname = v.GetTypeName() or ""
        if "StradaValue" in tname:
            s = format_strada_value(process, target, _val_addr(v), 3, 16)
        else:
            s = v.GetValue() or v.GetSummary() or ""
        result.AppendMessage("(%s) %s = %s" % (tname, nm, s))


def __lldb_init_module(debugger, _dict):
    debugger.HandleCommand('type summary add --no-value -F strada_lldb.strada_value_summary "StradaValue *"')
    debugger.HandleCommand('type summary add --no-value -F strada_lldb.strada_value_summary "StradaValue"')
    debugger.HandleCommand("command script add -f strada_lldb.cmd_strada_dump strada-dump")
    debugger.HandleCommand("command script add -f strada_lldb.cmd_strada_locals strada-locals")
