#!/usr/bin/env python3
"""
GDB Python pretty-printer and Strada runtime value inspector for compiled Strada binaries.

Usage in any GDB session (standalone terminal, VS Code cpptools, Neovim, Emacs):
    (gdb) source /path/to/strada_gdb.py
    (gdb) info locals
    (gdb) print my_var
    (gdb) strada-dump $my_hash
    (gdb) strada-locals
"""

import re
import struct
import gdb
import gdb.printing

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

SVF_UV = 1 << 5
SVF_BOOL = 1 << 6
SVF_SLOT_REF = 1 << 9
SVF_CELL_REF = 1 << 10


def _ptr_size():
    return gdb.lookup_type("void").pointer().sizeof


def _endian():
    try:
        if "big" in gdb.execute("show endian", to_string=True).lower():
            return ">"
    except Exception:
        pass
    return "<"


def _field_offset(tname, fname, fallback):
    try:
        t = gdb.lookup_type(tname)
        for f in t.fields():
            if f.name == fname:
                return f.bitpos // 8
    except Exception:
        pass
    return fallback


def _get_layouts():
    psize = _ptr_size()
    endian = _endian()
    try:
        ent_sz = gdb.lookup_type("StradaHashEntry").sizeof
    except Exception:
        ent_sz = psize * 2 + 8
    return {
        "psize": psize,
        "endian": endian,
        "sv_type": _field_offset("struct StradaValue", "type", 0),
        "sv_flags": _field_offset("struct StradaValue", "flags", 2),
        "sv_value": _field_offset("struct StradaValue", "value", 8),
        "sv_struct_size": _field_offset("struct StradaValue", "struct_size", 8 + psize),
        "sv_meta": _field_offset("struct StradaValue", "meta", 8 + psize * 2),
        "arr_elements": _field_offset("struct StradaArray", "elements", 0),
        "arr_size": _field_offset("struct StradaArray", "size", psize),
        "arr_head": _field_offset("struct StradaArray", "head", psize * 3 + 4),
        "hash_entries": _field_offset("struct StradaHash", "entries", 0),
        "hash_num_entries": _field_offset("struct StradaHash", "num_entries", psize * 3),
        "hash_next_slot": _field_offset("struct StradaHash", "next_slot", psize * 5),
        "ent_size": ent_sz,
        "ent_key": _field_offset("StradaHashEntry", "key", 0),
        "ent_value": _field_offset("StradaHashEntry", "value", psize),
        "str_len": _field_offset("StradaString", "len", 8),
        "str_data": _field_offset("StradaString", "data", 12),
        "meta_struct_name": _field_offset("StradaMetadata", "struct_name", 0),
        "meta_blessed_pkg": _field_offset("StradaMetadata", "blessed_package", psize),
        "cls_param_count": _field_offset("StradaClosure", "param_count", psize),
        "cls_capture_count": _field_offset("StradaClosure", "capture_count", psize + 4),
    }


def _read_bytes(inf, addr, size):
    try:
        return bytes(inf.read_memory(addr, size))
    except Exception:
        return None


def _read_u16(inf, addr, endian):
    b = _read_bytes(inf, addr, 2)
    return struct.unpack(endian + "H", b)[0] if b else 0


def _read_u32(inf, addr, endian):
    b = _read_bytes(inf, addr, 4)
    return struct.unpack(endian + "I", b)[0] if b else 0


def _read_i32(inf, addr, endian):
    b = _read_bytes(inf, addr, 4)
    return struct.unpack(endian + "i", b)[0] if b else 0


def _read_i64(inf, addr, endian):
    b = _read_bytes(inf, addr, 8)
    return struct.unpack(endian + "q", b)[0] if b else 0


def _read_u64(inf, addr, endian):
    b = _read_bytes(inf, addr, 8)
    return struct.unpack(endian + "Q", b)[0] if b else 0


def _read_f64(inf, addr, endian):
    b = _read_bytes(inf, addr, 8)
    return struct.unpack(endian + "d", b)[0] if b else 0.0


def _read_ptr(inf, addr, psize, endian):
    if psize == 4:
        return _read_u32(inf, addr, endian)
    return _read_u64(inf, addr, endian)


def _read_cstr(inf, addr, max_len=128):
    if not addr:
        return None
    b = _read_bytes(inf, addr, max_len)
    if b is None:
        return None
    nul = b.find(b"\x00")
    if nul >= 0:
        b = b[:nul]
    return b.decode("utf-8", errors="replace")


def _escape_str(raw_bytes, truncated=False):
    txt = raw_bytes.decode("utf-8", errors="replace")
    txt = txt.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t")
    return '"' + txt + ('..."' if truncated else '"')


def _read_strada_string(inf, ss_addr, lay, max_bytes=96):
    if not ss_addr:
        return '""'
    ln = _read_u32(inf, ss_addr + lay["str_len"], lay["endian"])
    take = min(ln, max_bytes)
    if take == 0:
        return '""'
    raw = _read_bytes(inf, ss_addr + lay["str_data"], take)
    if raw is None:
        return '"<unreadable>"'
    return _escape_str(raw, ln > max_bytes)


def format_strada_value(inf, addr, max_depth=4, max_items=16, seen=None, depth=0):
    if addr == 0:
        return "undef"

    lay = _get_layouts()
    psize = lay["psize"]
    endian = lay["endian"]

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

    if _read_bytes(inf, addr, 8 + psize * 3) is None:
        return "<invalid 0x%x>" % addr

    sv_type = _read_u16(inf, addr + lay["sv_type"], endian)
    sv_flags = _read_u16(inf, addr + lay["sv_flags"], endian)
    val_off = addr + lay["sv_value"]
    meta_addr = _read_ptr(inf, addr + lay["sv_meta"], psize, endian)

    blessed_pkg = None
    if meta_addr:
        pkg_ptr = _read_ptr(inf, meta_addr + lay["meta_blessed_pkg"], psize, endian)
        if pkg_ptr:
            blessed_pkg = _read_cstr(inf, pkg_ptr, 96)

    if sv_type == STRADA_UNDEF:
        return "undef"
    if sv_type == STRADA_INT:
        if sv_flags & SVF_BOOL:
            return "true" if _read_i64(inf, val_off, endian) != 0 else "false"
        if sv_flags & SVF_UV:
            return str(_read_u64(inf, val_off, endian))
        return str(_read_i64(inf, val_off, endian))
    if sv_type == STRADA_NUM:
        return "%g" % _read_f64(inf, val_off, endian)
    if sv_type == STRADA_STR:
        pv = _read_ptr(inf, val_off, psize, endian)
        if not pv:
            return '""'
        slen = _read_ptr(inf, addr + lay["sv_struct_size"], psize, endian)
        max_len = max(96, max_items * 6)
        take = min(slen, max_len)
        if take == 0:
            return '""'
        raw = _read_bytes(inf, pv, take)
        return _escape_str(raw, slen > max_len) if raw is not None else ("<str 0x%x>" % pv)

    if sv_type == STRADA_ARRAY:
        av = _read_ptr(inf, val_off, psize, endian)
        if not av:
            res = "[]"
        elif depth >= max_depth:
            sz = _read_ptr(inf, av + lay["arr_size"], psize, endian)
            res = "[... (%d items)]" % sz
        else:
            seen.add(addr)
            elems_ptr = _read_ptr(inf, av + lay["arr_elements"], psize, endian)
            sz = _read_ptr(inf, av + lay["arr_size"], psize, endian)
            head = _read_ptr(inf, av + lay["arr_head"], psize, endian)
            count = min(sz, max_items)
            parts = []
            for i in range(count):
                el_addr = _read_ptr(inf, elems_ptr + (head + i) * psize, psize, endian) if elems_ptr else 0
                parts.append(format_strada_value(inf, el_addr, max_depth, max_items, seen, depth + 1))
            if sz > count:
                parts.append("... (+%d more)" % (sz - count))
            seen.discard(addr)
            res = "[" + ", ".join(parts) + "]"
        return ('bless(%s, "%s")' % (res, blessed_pkg)) if blessed_pkg else res

    if sv_type == STRADA_HASH:
        hv = _read_ptr(inf, val_off, psize, endian)
        if not hv:
            res = "{}"
        elif depth >= max_depth:
            nent = _read_ptr(inf, hv + lay["hash_num_entries"], psize, endian)
            res = "{... (%d keys)}" % nent
        else:
            seen.add(addr)
            entries_ptr = _read_ptr(inf, hv + lay["hash_entries"], psize, endian)
            nent = _read_ptr(inf, hv + lay["hash_num_entries"], psize, endian)
            nslot = _read_ptr(inf, hv + lay["hash_next_slot"], psize, endian)
            parts = []
            shown = 0
            limit_slots = min(nslot, max_items * 4 + 32)
            for s in range(limit_slots):
                if shown >= max_items:
                    break
                eaddr = entries_ptr + s * lay["ent_size"]
                kptr = _read_ptr(inf, eaddr + lay["ent_key"], psize, endian) if entries_ptr else 0
                if not kptr:
                    continue
                vptr = _read_ptr(inf, eaddr + lay["ent_value"], psize, endian)
                kstr = _read_strada_string(inf, kptr, lay)
                vstr = format_strada_value(inf, vptr, max_depth, max_items, seen, depth + 1)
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
                slot_ptr = _read_ptr(inf, val_off, psize, endian)
                inner = _read_ptr(inf, slot_ptr, psize, endian) if slot_ptr else 0
            else:
                inner = _read_ptr(inf, val_off, psize, endian)
            inner_str = format_strada_value(inf, inner, max_depth, max_items, seen, depth + 1)
            seen.discard(addr)
            if blessed_pkg:
                return 'bless(%s, "%s")' % (inner_str, blessed_pkg)
            return "\\" + inner_str
        return ('bless(%s, "%s")' % (res, blessed_pkg)) if blessed_pkg else res

    if sv_type == STRADA_CLOSURE:
        cptr = _read_ptr(inf, val_off, psize, endian)
        if cptr:
            pc = _read_i32(inf, cptr + lay["cls_param_count"], endian)
            cc = _read_i32(inf, cptr + lay["cls_capture_count"], endian)
            return "<closure(params=%d, captures=%d)>" % (pc, cc)
        return "<closure>"

    if sv_type == STRADA_CELL:
        inner = _read_ptr(inf, val_off, psize, endian)
        return "cell(%s)" % format_strada_value(inf, inner, max_depth, max_items, seen, depth + 1)

    if sv_type == STRADA_CSTRUCT:
        sname = None
        if meta_addr:
            sp = _read_ptr(inf, meta_addr + lay["meta_struct_name"], psize, endian)
            sname = _read_cstr(inf, sp, 64) if sp else None
        return "<cstruct:%s 0x%x>" % (sname or "unknown", _read_ptr(inf, val_off, psize, endian))

    names = {
        STRADA_FILEHANDLE: "filehandle",
        STRADA_REGEX: "regex",
        STRADA_SOCKET: "socket",
        STRADA_CPOINTER: "cpointer",
        STRADA_FUTURE: "future",
        STRADA_CHANNEL: "channel",
        STRADA_ATOMIC: "atomic",
    }
    if sv_type in names:
        return "<%s 0x%x>" % (names[sv_type], _read_ptr(inf, val_off, psize, endian))

    return "<StradaValue type=%d @0x%x>" % (sv_type, addr)


class StradaValuePrinter:
    def __init__(self, val):
        self.val = val

    def to_string(self):
        inf = gdb.selected_inferior()
        if not inf or not inf.is_valid():
            return ""
        t = self.val.type.strip_typedefs()
        if t.code == gdb.TYPE_CODE_PTR:
            addr = int(self.val)
        else:
            addr = int(self.val.address) if self.val.address else 0
        return format_strada_value(inf, addr, max_depth=4, max_items=16)


def _lookup_printer(val):
    t = val.type.strip_typedefs()
    if t.code == gdb.TYPE_CODE_PTR:
        target = t.target().strip_typedefs()
        if target.tag == "StradaValue" or str(target) == "StradaValue":
            return StradaValuePrinter(val)
    elif t.tag == "StradaValue" or str(t) == "StradaValue":
        return StradaValuePrinter(val)
    return None


class StradaDumpCmd(gdb.Command):
    def __init__(self):
        super().__init__("strada-dump", gdb.COMMAND_DATA)

    def invoke(self, arg, from_tty):
        name = arg.strip()
        if name.startswith("$") or name.startswith("@") or name.startswith("%"):
            name = name[1:]
        if not name:
            print("Usage: strada-dump <var_or_expr>")
            return
        inf = gdb.selected_inferior()
        val = None
        for cand in (name, "v_" + name):
            try:
                val = gdb.parse_and_eval(cand)
                break
            except Exception:
                val = None
        if val is None:
            print("Variable not found: %s" % arg)
            return
        t = val.type.strip_typedefs()
        addr = int(val) if t.code == gdb.TYPE_CODE_PTR else (int(val.address) if val.address else 0)
        print(format_strada_value(inf, addr, max_depth=6, max_items=64))


class StradaLocalsCmd(gdb.Command):
    def __init__(self):
        super().__init__("strada-locals", gdb.COMMAND_DATA)

    def invoke(self, arg, from_tty):
        inf = gdb.selected_inferior()
        frame = gdb.selected_frame()
        block = frame.block()
        seen = set()
        while block and not block.is_global:
            for sym in block:
                if not (sym.is_argument or sym.is_variable):
                    continue
                nm = sym.name
                if nm in seen or nm.startswith("__") or nm in ("_argc", "_argv"):
                    continue
                seen.add(nm)
                val = sym.value(frame)
                tname = str(val.type)
                if "StradaValue" in tname:
                    t = val.type.strip_typedefs()
                    addr = int(val) if t.code == gdb.TYPE_CODE_PTR else (int(val.address) if val.address else 0)
                    print("(%s) %s = %s" % (tname, nm, format_strada_value(inf, addr, max_depth=3, max_items=16)))
                else:
                    print("(%s) %s = %s" % (tname, nm, str(val)))
            block = block.superblock


gdb.pretty_printers.append(_lookup_printer)
StradaDumpCmd()
StradaLocalsCmd()
