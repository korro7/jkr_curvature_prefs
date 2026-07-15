import ctypes
import hashlib
import pathlib
import struct
import sys
import unittest


ROOT = pathlib.Path(__file__).resolve().parent
RELEASE_DIR = ROOT / "x64" / "Release"
DLL_PATH = RELEASE_DIR / "jkr_src_2010_10.dll"
SHA256_PATH = RELEASE_DIR / "jkr_src_2010_10.sha256"


class ReleaseArtifactTests(unittest.TestCase):
    def test_committed_sha256_matches_release_dll(self):
        self.assertTrue(DLL_PATH.is_file(), f"release DLL is missing: {DLL_PATH}")
        self.assertTrue(
            SHA256_PATH.is_file(),
            f"release SHA-256 sidecar is missing: {SHA256_PATH}",
        )

        tokens = SHA256_PATH.read_text(encoding="ascii").split()
        self.assertGreaterEqual(len(tokens), 1, "release SHA-256 sidecar is empty")
        recorded = tokens[0].lower()
        self.assertRegex(recorded, r"^[0-9a-f]{64}$")
        actual = hashlib.sha256(DLL_PATH.read_bytes()).hexdigest()
        self.assertEqual(recorded, actual, "release DLL does not match its SHA-256 sidecar")

    def test_release_dll_is_x64_pe(self):
        image = DLL_PATH.read_bytes()
        self.assertGreaterEqual(len(image), 0x40, "release DLL is too small for a DOS header")
        self.assertEqual(image[:2], b"MZ", "release DLL has no DOS MZ signature")
        pe_offset = struct.unpack_from("<I", image, 0x3C)[0]
        self.assertLessEqual(pe_offset + 6, len(image), "release DLL has a truncated PE header")
        self.assertEqual(image[pe_offset : pe_offset + 4], b"PE\0\0")
        machine = struct.unpack_from("<H", image, pe_offset + 4)[0]
        self.assertEqual(machine, 0x8664, f"expected x64 PE machine 0x8664, got 0x{machine:04X}")

    @unittest.skipUnless(sys.platform == "win32", "DLL export checks require Windows")
    def test_core_exports_and_interface_version(self):
        plugin = ctypes.WinDLL(str(DLL_PATH))

        get_instance = plugin.GETCMINSTANCE
        release_instance = plugin.RELEASECMINSTANCE
        get_version = plugin.GETCMINTERFACEVERSION

        get_instance.argtypes = []
        get_instance.restype = ctypes.c_void_p
        release_instance.argtypes = [ctypes.c_void_p]
        release_instance.restype = None
        get_version.argtypes = []
        get_version.restype = ctypes.c_uint32

        self.assertEqual(get_version(), 0x00020300)
        instance = get_instance()
        self.assertTrue(instance, "GETCMINSTANCE returned a null plugin pointer")
        release_instance(instance)


if __name__ == "__main__":
    unittest.main()
