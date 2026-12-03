"""Exercise the installed C ABI without a C++ compiler or SDK source tree."""
import argparse
import ctypes as C
import os
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("prefix", type=Path)
args = parser.parse_args()
bindir = args.prefix.resolve() / "bin"
dll_search = os.add_dll_directory(str(bindir))
sdk = C.CDLL(str(bindir / "redclaw_p2p-1.dll"))
handle = C.c_void_p


class Options(C.Structure):
    _fields_ = [
        ("struct_size", C.c_uint32),
        ("service", C.c_char_p), ("pairing", C.c_char_p), ("credential", C.c_char_p),
        ("uri", C.c_char_p), ("bind", C.c_char_p),
        ("port", C.c_uint16), ("upnp", C.c_uint16), ("timeout", C.c_uint32),
    ]


def bind(name, result, *parameters):
    fn = getattr(sdk, "rcp2p_" + name)
    fn.argtypes = parameters
    fn.restype = result
    return fn


abi_version = bind("abi_version", C.c_uint32)
make_verifier = bind("make_verifier", C.c_int32, C.c_char_p, C.c_void_p, C.c_size_t)
listen = bind("server_listen", C.c_int32, C.POINTER(Options), C.POINTER(handle))
wait = bind("server_wait_event", C.c_int32, handle, C.c_uint32, C.POINTER(handle))
release_event = bind("event_release", None, handle)
close = bind("server_close", None, handle)
release = bind("server_release", None, handle)
assert abi_version() == 1
assert listen(None, None) == 3
secret = os.urandom(32).hex().encode()
verifier = C.create_string_buffer(1024)
assert make_verifier(secret, verifier, 1) == 8
assert make_verifier(secret, verifier, len(verifier)) == 0
opts = Options(C.sizeof(Options), b"abi-test", os.urandom(32).hex().encode(), verifier.value,
               None, None, 0, 0, 1000)
server = handle()
opts.struct_size = 1
assert listen(C.byref(opts), C.byref(server)) == 3 and not server
opts.struct_size = C.sizeof(Options)
assert listen(C.byref(opts), C.byref(server)) == 0 and server
try:
    close(server)
    close(server)
    for _ in range(4):
        ev = handle()
        status = wait(server, 5000, C.byref(ev))
        if status == 2:
            assert not ev
            break
        assert status == 0 and ev
        release_event(ev)
    else:
        raise AssertionError("C endpoint did not terminate")
finally:
    release(server)
print("C ABI version, verifier sizing, options validation and close/drain/release passed.")
