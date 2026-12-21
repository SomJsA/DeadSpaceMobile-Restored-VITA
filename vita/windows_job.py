"""A Windows Job Object for containing a launcher and all of its children."""
from __future__ import annotations

import ctypes as ct
from ctypes import wintypes as wt


class BasicLimits(ct.Structure):
    _fields_ = [
        ("PerProcessUserTimeLimit", ct.c_longlong), ("PerJobUserTimeLimit", ct.c_longlong),
        ("LimitFlags", wt.DWORD), ("MinimumWorkingSetSize", ct.c_size_t),
        ("MaximumWorkingSetSize", ct.c_size_t), ("ActiveProcessLimit", wt.DWORD),
        ("Affinity", ct.c_size_t), ("PriorityClass", wt.DWORD), ("SchedulingClass", wt.DWORD),
    ]


class ExtendedLimits(ct.Structure):
    _fields_ = [
        ("BasicLimitInformation", BasicLimits), ("IoInfo", ct.c_ulonglong * 6),
        ("ProcessMemoryLimit", ct.c_size_t), ("JobMemoryLimit", ct.c_size_t),
        ("PeakProcessMemoryUsed", ct.c_size_t), ("PeakJobMemoryUsed", ct.c_size_t),
    ]


KILL_ON_JOB_CLOSE = 0x2000
BASIC_PROCESS_ID_LIST = 3
EXTENDED_LIMIT_INFORMATION = 9
ERROR_MORE_DATA = 234
PROCESS_SET_QUOTA = 0x100
PROCESS_TERMINATE = 1


class WindowsJob:
    def __init__(self) -> None:
        self.kernel = ct.WinDLL("kernel32", use_last_error=True)
        api = self.kernel
        api.CreateJobObjectW.argtypes = (ct.c_void_p, wt.LPCWSTR)
        api.CreateJobObjectW.restype = wt.HANDLE
        api.OpenProcess.argtypes = (wt.DWORD, wt.BOOL, wt.DWORD)
        api.OpenProcess.restype = wt.HANDLE
        api.CloseHandle.argtypes = (wt.HANDLE,)
        api.AssignProcessToJobObject.argtypes = (wt.HANDLE, wt.HANDLE)
        api.SetInformationJobObject.argtypes = (wt.HANDLE, ct.c_int, ct.c_void_p, wt.DWORD)
        api.QueryInformationJobObject.argtypes = (wt.HANDLE, ct.c_int, ct.c_void_p, wt.DWORD, ct.c_void_p)
        api.TerminateJobObject.argtypes = (wt.HANDLE, wt.UINT)
        self.handle = api.CreateJobObjectW(None, None)
        if not self.handle:
            raise ct.WinError(ct.get_last_error())
        limits = ExtendedLimits()
        limits.BasicLimitInformation.LimitFlags = KILL_ON_JOB_CLOSE
        if not api.SetInformationJobObject(self.handle, EXTENDED_LIMIT_INFORMATION,
                                           ct.byref(limits), ct.sizeof(limits)):
            error = ct.WinError(ct.get_last_error())
            api.CloseHandle(self.handle)
            raise error

    def __enter__(self) -> WindowsJob:
        return self

    def __exit__(self, *_exc: object) -> None:
        self.kernel.CloseHandle(self.handle)

    def add(self, pid: int) -> None:
        process = self.kernel.OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, False, pid)
        if not process:
            raise ct.WinError(ct.get_last_error())
        try:
            if not self.kernel.AssignProcessToJobObject(self.handle, process):
                raise ct.WinError(ct.get_last_error())
        finally:
            self.kernel.CloseHandle(process)

    def pids(self) -> list[int]:
        # JOBOBJECT_BASIC_PROCESS_ID_LIST is two DWORDs followed by ULONG_PTRs.
        header_size = 2 * ct.sizeof(wt.DWORD)
        slots = 16
        while True:
            buffer = ct.create_string_buffer(header_size + slots * ct.sizeof(ct.c_size_t))
            if self.kernel.QueryInformationJobObject(self.handle, BASIC_PROCESS_ID_LIST,
                                                     buffer, ct.sizeof(buffer), None):
                count = wt.DWORD.from_buffer(buffer, ct.sizeof(wt.DWORD)).value
                return list((ct.c_size_t * count).from_buffer(buffer, header_size))
            error = ct.get_last_error()
            if error != ERROR_MORE_DATA:
                raise ct.WinError(error)
            slots *= 2

    def terminate(self) -> None:
        if not self.kernel.TerminateJobObject(self.handle, 1):
            raise ct.WinError(ct.get_last_error())
