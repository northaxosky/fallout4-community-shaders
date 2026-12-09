import ctypes
import os
import re
import struct

_HRESULT = ctypes.c_long
_OPEN = ctypes.WINFUNCTYPE(
    _HRESULT, ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_void_p,
    ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(ctypes.c_uint))
_CLOSE = ctypes.WINFUNCTYPE(_HRESULT, ctypes.c_void_p, ctypes.c_void_p)
_BLOB_POINTER = ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)
_BLOB_SIZE = ctypes.WINFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)
_BLOB_RELEASE = ctypes.WINFUNCTYPE(ctypes.c_ulong, ctypes.c_void_p)
_E_FAIL = -2147467259


class _Macro(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char_p), ("definition", ctypes.c_char_p)]


class _IncludeVtbl(ctypes.Structure):
    _fields_ = [("open", _OPEN), ("close", _CLOSE)]


class _Include(ctypes.Structure):
    _fields_ = [("vtbl", ctypes.POINTER(_IncludeVtbl))]


def dxbc_chunks(data):
    if data[:4] != b"DXBC":
        return {}
    count = struct.unpack_from("<I", data, 28)[0]
    chunks = {}
    for index in range(count):
        offset = struct.unpack_from("<I", data, 32 + 4 * index)[0]
        size = struct.unpack_from("<I", data, offset + 4)[0]
        chunks[data[offset:offset + 4].decode("ascii", "replace")] = (
            data[offset + 8:offset + 8 + size])
    return chunks


def _env_value(spdb, key):
    marker = key + b"\x00"
    start = spdb.find(marker)
    if start < 0:
        return None
    start += len(marker)
    return spdb[start:spdb.index(b"\x00", start)].decode("utf-8", "replace")


def shader_recipe(data, source_files):
    spdb = dxbc_chunks(data).get("SPDB")
    if spdb is None or not source_files:
        return None
    flags = _env_value(spdb, b"hlslFlags")
    defines = _env_value(spdb, b"hlslDefines")
    if flags is None or defines is None:
        return None
    return {
        "source": source_files[0],
        "entry": _env_value(spdb, b"hlslEntry"),
        "target": _env_value(spdb, b"hlslTarget"),
        "flags": int(flags, 0),
        # FXC records macros as one "/DNAME=VALUE" list; values hold no spaces.
        "defines": [tuple((item + "=").split("=", 2)[:2])
                    for item in re.findall(r"/D(\S+)", defines)],
    }


def source_path(captured, shader_root):
    parts = [part for part in re.split(r"[\\/]+", os.path.splitdrive(captured)[1]) if part]
    # Longest existing tail, so FO4\OccluderCullCS.hlsl keeps its folder.
    for index in range(len(parts)):
        relative = os.path.join(*parts[index:])
        if os.path.isfile(os.path.join(shader_root, relative)):
            return relative
    return None


def compile_recipe(recipe, shader_root, compiler):
    # Like SourceCompile.cpp: every include resolves from the root only.
    relative = source_path(recipe["source"], shader_root)
    if relative is None:
        raise FileNotFoundError("{} has no match under {}".format(
            recipe["source"], shader_root))
    source = os.path.join(shader_root, relative)
    with open(source, "rb") as stream:
        text = stream.read()
    opened = {}

    def open_include(this, kind, name, parent, data, size):
        try:
            path = os.path.normpath(os.path.join(shader_root, name.decode("utf-8")))
            with open(path, "rb") as stream:
                buffer = ctypes.create_string_buffer(stream.read())
            opened[ctypes.addressof(buffer)] = buffer
            data[0] = ctypes.addressof(buffer)
            size[0] = len(buffer) - 1
            return 0
        except Exception:
            return _E_FAIL

    def close_include(this, data):
        opened.pop(data, None)
        return 0

    vtbl = _IncludeVtbl(_OPEN(open_include), _CLOSE(close_include))
    include = _Include(ctypes.pointer(vtbl))
    macros = (_Macro * (len(recipe["defines"]) + 1))(
        *[_Macro(name.encode(), value.encode()) for name, value in recipe["defines"]])
    library = ctypes.WinDLL(compiler)
    code = ctypes.c_void_p()
    errors = ctypes.c_void_p()
    result = library.D3DCompile(
        text, len(text), source.encode("utf-8"), macros, ctypes.byref(include),
        recipe["entry"].encode(), recipe["target"].encode(),
        ctypes.c_uint(recipe["flags"]), ctypes.c_uint(0),
        ctypes.byref(code), ctypes.byref(errors))
    message = _blob_bytes(errors).decode("utf-8", "replace")
    bytecode = _blob_bytes(code)
    if result < 0 or not bytecode:
        raise RuntimeError("D3DCompile failed ({:#010x}): {}".format(
            result & 0xFFFFFFFF, message.strip()[:2000]))
    return bytecode


def _blob_bytes(blob):
    if not blob.value:
        return b""
    vtable = ctypes.cast(ctypes.cast(blob, ctypes.POINTER(ctypes.c_void_p))[0],
                         ctypes.POINTER(ctypes.c_void_p))
    pointer = _BLOB_POINTER(vtable[3])(blob)
    size = _BLOB_SIZE(vtable[4])(blob)
    data = ctypes.string_at(pointer, size)
    _BLOB_RELEASE(vtable[2])(blob)
    return data
