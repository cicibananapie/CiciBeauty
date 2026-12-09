# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT

"""Shared assertions for Windows staging/publication regression tests."""


class InheritedAclAssertions:
    def assert_inherited_acl(self, *paths):
        import ctypes
        from ctypes import wintypes

        security = ctypes.WinDLL("advapi32", use_last_error=True)
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        security.GetNamedSecurityInfoW.argtypes = [
            wintypes.LPWSTR, ctypes.c_int, wintypes.DWORD,
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
            ctypes.POINTER(ctypes.c_void_p),
        ]
        security.GetSecurityDescriptorControl.argtypes = [
            ctypes.c_void_p, ctypes.POINTER(wintypes.WORD), ctypes.POINTER(wintypes.DWORD),
        ]
        kernel.LocalFree.argtypes = [ctypes.c_void_p]
        for path in paths:
            descriptor = ctypes.c_void_p()
            self.assertEqual(0, security.GetNamedSecurityInfoW(
                str(path), 1, 4, None, None, None, None, ctypes.byref(descriptor)), str(path))
            try:
                control, revision = wintypes.WORD(), wintypes.DWORD()
                self.assertTrue(security.GetSecurityDescriptorControl(
                    descriptor, ctypes.byref(control), ctypes.byref(revision)))
                self.assertFalse(control.value & 0x1000, f"Private ACL retained on {path}")
            finally:
                kernel.LocalFree(descriptor)
