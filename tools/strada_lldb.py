#!/usr/bin/env python3
"""
LLDB type summary and Strada runtime value inspector for compiled Strada binaries.

Usage in any LLDB session (standalone terminal, VS Code CodeLLDB, Xcode):
    (lldb) command script import /path/to/strada_lldb.py
    (lldb) frame variable
    (lldb) strada-dump $my_hash
    (lldb) strada-locals
"""

import struct
import re
import lldb

# StradaType enum values from runtime/strada_runtime.h
STRADA_UNDEF = 0
STRADA_INT = 1
STRADA_NUM = 2
STRADA_STR = 3
STRADA_ARRAY = 4
STRADA_HASH = 5
STRADA_REF = 6
STRADA_FILEHANDLE = 7
STRADA_REGEX = 8
STRADA_SOCKET = 9
STRADA_CSTRUCT = 10
STRADA_CPOINTER = 11
STRADA_CLOSURE = 12
STRADA_FUTURE = 13
STRADA_CHANNEL = 14
STRADA_ATOMIC = 15
STRADA_CELL = 16

# StradaValue.flags bits
SVF_UV = 1 << 5
SVF_BOOL = 1 << 6
SVF_SLOT_REF = 1 << 9
SVF_CELL_REF = 1 << 10

_LAYOUT_CACHE = {}


def _endian_prefix(target):
    return ">" if target.GetByteOrder() == lldb.eByteOrderBig else "<"


def _field_offset(sbtype, name, fallback):
    if not sbtype or not sbtype.IsValid():
        return fallback
    n = sbtype.GetNumberOfFields()
    for i in range(n):
        f = sbtype.GetFieldAtIndex(i)
        if f and f.IsValid() and f.GetName() == name:
            return f.GetOffsetInBytes()
    return fallback


def _get_layouts(target):
    tid = target.GetExecutable().GetFilename() or "default"
    psize = target.GetAddressByteSize() or 8
    key = (tid, psize)
    if key in _LAYOUT_CACHE:
        return _LAYOUT_CACHE[key]

    sv_t = target.FindFirstType("StradaValue")
    arr_t = target.FindFirstType("StradaArray")
    hash_t = target.FindFirstType("StradaHash")
    ent_t = target.FindFirstType("StradaHashEntry")
    str_t = target.FindFirstType("StradaString")
    meta_t = target.FindFirstType("StradaMetadata")
    cls_t = target.FindFirstType("StradaClosure")

    ent_sz = ent_t.GetByteSize() if (ent_t and ent_t.IsValid() and ent_t.GetByteSize() > 0) else (psize * 2 + 8)
    layouts = {
        "psize": psize,
        "endian": _endian_prefix(target),
        "sv_type": _field_offset(sv_t, "type", 0),
        "sv_flags": _field_offset(sv_t, "flags", 2),
        "sv_value": _field_offset(sv_t, "value", 8),
        "sv_struct_size": _field_offset(sv_t, "struct_size", 8 + psize),
        "sv_meta": _field_offset(sv_t, "meta", 8 + psize * 2),
        "arr_elements": _field_offset(arr_t, "elements", 0),
        "arr_size": _field_offset(arr_t, "size", psize),
        "arr_head": _field_offset(arr_t, "head", psize * 3 + (4 if psize == 8 else 4)),
        "hash_entries": _field_offset(hash_t, "entries", 0),
        "hash_num_entries": _field_offset(hash_t, "num_entries", psize * 3),
        "hash_next_slot": _field_offset(hash_t, "next_slot", psize * 5),
        "ent_size": ent_sz,
        "ent_key": _field_offset(ent_t, "key", 0),
        "ent_value": _field_offset(ent_t, "value", psize),
        "str_len": _field_offset(str_t, "len", 8),
        "str_data": _field_offset(str_t, "data", 12),
        "meta_struct_name": _field_offset(meta_t, "struct_name", 0),
        "meta_blessed_pkg": _field_offset(meta_t, "blessed_package", psize),
        "cls_param_count": _field_offset(cls_t, "param_count", psize),
        "cls_capture_count": _field_offset(cls_t, "capture_count", psize + 4),
    }
    _LAYOUT_CACHE[key] = layouts
    return layouts


def _read_bytes(process, addr, size):
    err = lldb.SBError()
    data = process.ReadMemory(addr, size, err)
    if err.Fail() or data is None or len(data) < size:
        return None
    return data


def _read_u16(process, addr, endian):
    b = _read_bytes(process, addr, 2)
    return struct.unpack(endian + "H", b)[0] if b else 0


def _read_u32(process, addr, endian):
    b = _read_bytes(process, addr, 4)
    return struct.unpack(endian + "I", b)[0] if b else 0


def _read_i32(process, addr, endian):
    b = _read_bytes(process, addr, 4)
    return struct.unpack(endian + "i", b)[0] if b else 0


def _read_i64(process, addr, endian):
    b = _read_bytes(process, addr, 8)
    return struct.unpack(endian + "q", b)[0] if b else 0


def _read_u64(process, addr, endian):
    b = _read_bytes(process, addr, 8)
    return struct.unpack(endian + "Q", b)[0] if b else 0


def _read_f64(process, addr, endian):
    b = _read_bytes(process, addr, 8)
    return struct.unpack(endian + "d", b)[0] if b else 0.0


def _read_ptr(process, addr, psize, endian):
    err = lldb.SBError()
    v = process.ReadPointerFromMemory(addr, err)
    if err.Success():
        return v
    if psize == 4:
        return _read_u32(process, addr, endian)
    return _read_u64(process, addr, endian)


def _read_cstr(process, addr, max_len=128):
    if not addr:
        return None
    err = lldb.SBError()
    s = process.ReadCStringFromMemory(addr, max_len, err)
    if err.Fail():
        return None
    return s


def _escape_str(raw_bytes, truncated=False):
    out = []
    for b in raw_bytes:
        if b == 0x22:
            out.append('\\"')
        elif b == 0x5C:
            out.append("\\\\")
        elif b == 0x0A:
            out.append("\\n")
        elif b == 0x0D:
            out.append("\\r")
        elif b == 0x09:
            out.append("\\t")
        elif 0x20 <= b < 0x7F:
            out.append(chr(b))
        else:
            out.append("\\x%02x" % b)
    s = "".join(out)
    return '"' + s + ('..."' if truncated else '"')


def _read_strada_string(process, ss_addr, lay, max_bytes=96):
    if not ss_addr:
        return '""'
    ln = _read_u32(process, ss_addr + lay["str_len"], lay["endian"])
    take = min(ln, max_bytes)
    if take == 0:
        return '""'
    raw = _read_bytes(process, ss_addr + lay["str_data"], take)
    if raw is None:
        return '"<unreadable>"'
    try:
        txt = raw.decode("utf-8", errors="replace")
        txt = txt.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t")
        return '"' + txt + ('..."' if ln > max_bytes else '"')
    except Exception:
        return _escape_str(raw, ln > max_bytes)


def format_strada_value(process, target, addr, max_depth=4, max_items=16, seen=None, depth=0):
    if addr == 0:
        return "undef"

    lay = _get_layouts(target)
    psize = lay["psize"]
    endian = lay["endian"]

    # Tagged integer (bit 0 == 1)
    if addr & 1:
        if psize == 4:
            u = (addr >> 1) & 0x7FFFFFFF
            val = u - 0x80000000 if (u & 0x40000000) else u
        else:
            u = (addr >> 1) & 0x7FFFFFFFFFFFFFFF
            val = u - 0x8000000000000000 if (u & 0x4000000000000000) else u
        return str(val)

    if seen is None:
        seen = set()
    if addr in seen:
        return "<cycle 0x%x>" % addr

    header = _read_bytes(process, addr, 8 + psize * 3)
    if header is None:
        return "<invalid 0x%x>" % addr

    sv_type = _read_u16(process, addr + lay["sv_type"], endian)
    sv_flags = _read_u16(process, addr + lay["sv_flags"], endian)
    val_off = addr + lay["sv_value"]
    meta_addr = _read_ptr(process, addr + lay["sv_meta"], psize, endian)

    blessed_pkg = None
    if meta_addr:
        pkg_ptr = _read_ptr(process, meta_addr + lay["meta_blessed_pkg"], psize, endian)
        if pkg_ptr:
            blessed_pkg = _read_cstr(process, pkg_ptr, 96)

    if sv_type == STRADA_UNDEF:
        return "undef"

    if sv_type == STRADA_INT:
        if sv_flags & SVF_BOOL:
            iv = _read_i64(process, val_off, endian)
            return "true" if iv != 0 else "false"
        if sv_flags & SVF_UV:
            return str(_read_u64(process, val_off, endian))
        return str(_read_i64(process, val_off, endian))

    if sv_type == STRADA_NUM:
        nv = _read_f64(process, val_off, endian)
        return "%g" % nv

    if sv_type == STRADA_STR:
        pv = _read_ptr(process, val_off, psize, endian)
        if not pv:
            return '""'
        slen = _read_ptr(process, addr + lay["sv_struct_size"], psize, endian)
        max_len = max(96, max_items * 6)
        take = min(slen, max_len)
        if take == 0:
            return '""'
        raw = _read_bytes(process, pv, take)
        if raw is None:
            return "<str 0x%x>" % pv
        try:
            txt = raw.decode("utf-8", errors="replace")
            txt = txt.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t")
            return '"' + txt + ('..."' if slen > max_len else '"')
        except Exception:
            return _escape_str(raw, slen > max_len)

    if sv_type == STRADA_ARRAY:
        av = _read_ptr(process, val_off, psize, endian)
        if not av:
            res = "[]"
        elif depth >= max_depth:
            sz = _read_ptr(process, av + lay["arr_size"], psize, endian)
            res = "[... (%d items)]" % sz
        else:
            seen.add(addr)
            elems_ptr = _read_ptr(process, av + lay["arr_elements"], psize, endian)
            sz = _read_ptr(process, av + lay["arr_size"], psize, endian)
            head = _read_ptr(process, av + lay["arr_head"], psize, endian)
            count = min(sz, max_items)
            parts = []
            for i in range(count):
                el_addr = _read_ptr(process, elems_ptr + (head + i) * psize, psize, endian) if elems_ptr else 0
                parts.append(format_strada_value(process, target, el_addr, max_depth, max_items, seen, depth + 1))
            if sz > count:
                parts.append("... (+%d more)" % (sz - count))
            seen.discard(addr)
            res = "[" + ", ".join(parts) + "]"
        return ('bless(%s, "%s")' % (res, blessed_pkg)) if blessed_pkg else res

    if sv_type == STRADA_HASH:
        hv = _read_ptr(process, val_off, psize, endian)
        if not hv:
            res = "{}"
        elif depth >= max_depth:
            nent = _read_ptr(process, hv + lay["hash_num_entries"], psize, endian)
            res = "{... (%d keys)}" % nent
        else:
            seen.add(addr)
            entries_ptr = _read_ptr(process, hv + lay["hash_entries"], psize, endian)
            nent = _read_ptr(process, hv + lay["hash_num_entries"], psize, endian)
            nslot = _read_ptr(process, hv + lay["hash_next_slot"], psize, endian)
            parts = []
            shown = 0
            limit_slots = min(nslot, max_items * 4 + 32)
            for s in range(limit_slots):
                if shown >= max_items:
                    break
                eaddr = entries_ptr + s * lay["ent_size"]
                kptr = _read_ptr(process, eaddr + lay["ent_key"], psize, endian) if entries_ptr else 0
                if not kptr:
                    continue
                vptr = _read_ptr(process, eaddr + lay["ent_value"], psize, endian)
                kstr = _read_strada_string(process, kptr, lay)
                vstr = format_strada_value(process, target, vptr, max_depth, max_items, seen, depth + 1)
                parts.append("%s => %s" % (kstr, vstr))
                shown += 1
            if nent > shown:
                parts.append("... (+%d more)" % (nent - shown))
            seen.discard(addr)
            res = "{" + ", ".join(parts) + "}"
        return ('bless(%s, "%s")' % (res, blessed_pkg)) if blessed_pkg else res

    if sv_type == STRADA_REF:
        if depth >= max_depth:
            res = "\\<ref>"
        else:
            seen.add(addr)
            if sv_flags & (SVF_SLOT_REF | SVF_CELL_REF):
                slot_ptr = _read_ptr(process, val_off, psize, endian)
                inner = _read_ptr(process, slot_ptr, psize, endian) if slot_ptr else 0
            else:
                inner = _read_ptr(process, val_off, psize, endian)
            inner_str = format_strada_value(process, target, inner, max_depth, max_items, seen, depth + 1)
            seen.discard(addr)
            if blessed_pkg:
                return 'bless(%s, "%s")' % (inner_str, blessed_pkg)
            return "\\" + inner_str
        return ('bless(%s, "%s")' % (res, blessed_pkg)) if blessed_pkg else res

    if sv_type == STRADA_CLOSURE:
        cptr = _read_ptr(process, val_off, psize, endian)
        if cptr:
            pc = _read_i32(process, cptr + lay["cls_param_count"], endian)
            cc = _read_i32(process, cptr + lay["cls_capture_count"], endian)
            return "<closure(params=%d, captures=%d)>" % (pc, cc)
        return "<closure>"

    if sv_type == STRADA_CELL:
        inner = _read_ptr(process, val_off, psize, endian)
        return "cell(%s)" % format_strada_value(process, target, inner, max_depth, max_items, seen, depth + 1)

    if sv_type == STRADA_FILEHANDLE:
        return "<filehandle 0x%x>" % _read_ptr(process, val_off, psize, endian)
    if sv_type == STRADA_REGEX:
        return "<regex 0x%x>" % _read_ptr(process, val_off, psize, endian)
    if sv_type == STRADA_SOCKET:
        return "<socket 0x%x>" % _read_ptr(process, val_off, psize, endian)
    if sv_type == STRADA_CSTRUCT:
        sname = None
        if meta_addr:
            sp = _read_ptr(process, meta_addr + lay["meta_struct_name"], psize, endian)
            sname = _read_cstr(process, sp, 64) if sp else None
        return "<cstruct:%s 0x%x>" % (sname or "unknown", _read_ptr(process, val_off, psize, endian))
    if sv_type == STRADA_CPOINTER:
        return "<cpointer 0x%x>" % _read_ptr(process, val_off, psize, endian)
    if sv_type == STRADA_FUTURE:
        return "<future 0x%x>" % _read_ptr(process, val_off, psize, endian)
    if sv_type == STRADA_CHANNEL:
        return "<channel 0x%x>" % _read_ptr(process, val_off, psize, endian)
    if sv_type == STRADA_ATOMIC:
        return "<atomic %d>" % _read_i64(process, val_off, endian)

    return "<StradaValue type=%d @0x%x>" % (sv_type, addr)


def strada_value_summary(valobj, internal_dict):
    try:
        if not valobj or not valobj.IsValid():
            return "undef"
        target = valobj.GetTarget()
        process = target.GetProcess() if target else None
        if not process or not process.IsValid():
            return ""
        if valobj.TypeIsPointerType():
            addr = valobj.GetValueAsUnsigned(0)
        else:
            addr = valobj.AddressOf().GetValueAsUnsigned(0)
        return format_strada_value(process, target, addr, max_depth=4, max_items=16)
    except Exception as exc:
        return "<strada error: %s>" % exc


def _resolve_var(frame, raw_name):
    name = raw_name.strip()
    if name.startswith("$") or name.startswith("@") or name.startswith("%"):
        name = name[1:]
    v = frame.FindVariable(name)
    if v and v.IsValid():
        return v
    if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", name):
        v = frame.EvaluateExpression(raw_name.strip())
        if v and v.IsValid():
            return v
    else:
        for cand in (name, "v_" + name):
            v = frame.FindVariable(cand)
            if v and v.IsValid():
                return v
        v = frame.EvaluateExpression(name)
        if v and v.IsValid():
            return v
    return None


def cmd_strada_dump(debugger, command, result, internal_dict):
    args = command.strip()
    if not args:
        result.SetError("Usage: strada-dump <var_or_expr>")
        return
    target = debugger.GetSelectedTarget()
    process = target.GetProcess() if target else None
    thread = process.GetSelectedThread() if process else None
    frame = thread.GetSelectedFrame() if thread else None
    if not frame or not frame.IsValid():
        result.SetError("No active stack frame.")
        return
    valobj = _resolve_var(frame, args)
    if not valobj or not valobj.IsValid():
        result.SetError("Variable not found: %s" % args)
        return
    if valobj.TypeIsPointerType():
        addr = valobj.GetValueAsUnsigned(0)
    else:
        addr = valobj.AddressOf().GetValueAsUnsigned(0)
    out = format_strada_value(process, target, addr, max_depth=6, max_items=64)
    result.AppendMessage(out)


def cmd_strada_locals(debugger, command, result, internal_dict):
    target = debugger.GetSelectedTarget()
    process = target.GetProcess() if target else None
    thread = process.GetSelectedThread() if process else None
    frame = thread.GetSelectedFrame() if thread else None
    if not frame or not frame.IsValid():
        result.SetError("No active stack frame.")
        return
    vals = frame.GetVariables(True, True, False, True)
    count = vals.GetSize()
    for i in range(count):
        v = vals.GetValueAtIndex(i)
        if not v or not v.IsValid():
            continue
        nm = v.GetName() or ""
        if nm.startswith("__") or nm in ("_argc", "_argv"):
            continue
        tname = v.GetTypeName() or ""
        if "StradaValue" in tname:
            if v.TypeIsPointerType():
                addr = v.GetValueAsUnsigned(0)
            else:
                addr = v.AddressOf().GetValueAsUnsigned(0)
            s = format_strada_value(process, target, addr, max_depth=3, max_items=16)
            result.AppendMessage("(%s) %s = %s" % (tname, nm, s))
        else:
            val_s = v.GetValue() or v.GetSummary() or ""
            result.AppendMessage("(%s) %s = %s" % (tname, nm, val_s))


def __lldb_init_module(debugger, internal_dict):
    debugger.HandleCommand(
        'type summary add --no-value -F strada_lldb.strada_value_summary "StradaValue *"'
    )
    debugger.HandleCommand(
        'type summary add --no-value -F strada_lldb.strada_value_summary "StradaValue"'
    )
    debugger.HandleCommand(
        "command script add -f strada_lldb.cmd_strada_dump strada-dump"
    )
    debugger.HandleCommand(
        "command script add -f strada_lldb.cmd_strada_locals strada-locals"
    )
