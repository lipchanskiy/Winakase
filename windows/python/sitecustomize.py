"""POSIX bits Omarchy's Python helpers use that Python lacks on Windows.

Loaded automatically (this directory is on PYTHONPATH for every Omarchy Python
helper the shell runs). Only harmless stand-ins: open flags that have no Windows
meaning become 0, and the effective uid is 0, which is what os.stat() reports for
st_uid on Windows, so "owned by me" checks hold.
"""

import os

for _name in ("O_NOFOLLOW", "O_NONBLOCK", "O_NOCTTY", "O_DIRECTORY"):
  if not hasattr(os, _name):
    setattr(os, _name, 0)
if not hasattr(os, "O_CLOEXEC"):
  os.O_CLOEXEC = getattr(os, "O_NOINHERIT", 0)
for _name in ("getuid", "geteuid", "getgid", "getegid"):
  if not hasattr(os, _name):
    setattr(os, _name, lambda: 0)


# --- Executables without their extension ------------------------------------
# POSIX helpers look a program up as "<dir>/codex" and run that path. On Windows the
# file is codex.exe; CreateProcess appends ".exe" to an extensionless path by itself,
# so only the existence checks need to know.
import os.path as _osp

_isfile = _osp.isfile
_access = os.access


def _exe_twin(path):
  try:
    path = os.fspath(path)
  except TypeError:
    return False
  if isinstance(path, bytes) or _osp.splitext(path)[1]:
    return False
  return _isfile(path + ".exe")


def _isfile_with_exe(path):
  return _isfile(path) or _exe_twin(path)


def _access_with_exe(path, mode, *args, **kwargs):
  if _access(path, mode, *args, **kwargs):
    return True
  return not isinstance(path, int) and _exe_twin(path) and _access(os.fspath(path) + ".exe", mode)


_osp.isfile = _isfile_with_exe
os.access = _access_with_exe


# --- select() on pipes -------------------------------------------------------
# Windows select() takes sockets only; POSIX helpers also wait on a child's stdout
# pipe. Pipes are polled with PeekNamedPipe (readable when data waits or the writer
# closed it); sockets still go to the real select().
import ctypes as _ctypes
import msvcrt as _msvcrt
import select as _select
import time as _time
from ctypes import wintypes as _wt

_real_select = _select.select
_PeekNamedPipe = _ctypes.windll.kernel32.PeekNamedPipe
_PeekNamedPipe.argtypes = [_wt.HANDLE, _ctypes.c_void_p, _wt.DWORD, _ctypes.c_void_p, _ctypes.POINTER(_wt.DWORD), _ctypes.c_void_p]
_PeekNamedPipe.restype = _wt.BOOL


def _pipe_state(obj):
  """None if `obj` isn't a pipe, else whether a read would not block."""
  try:
    fd = obj if isinstance(obj, int) else obj.fileno()
    handle = _msvcrt.get_osfhandle(fd)
  except (OSError, AttributeError, ValueError):
    return None
  avail = _wt.DWORD(0)
  if _PeekNamedPipe(handle, None, 0, None, _ctypes.byref(avail), None):
    return avail.value > 0
  return True if _ctypes.GetLastError() == 109 else None  # ERROR_BROKEN_PIPE: EOF reads at once


def _select_with_pipes(rlist, wlist, xlist, timeout=None):
  pipes = [r for r in rlist if _pipe_state(r) is not None]
  if not pipes:
    return _real_select(rlist, wlist, xlist, timeout)
  others = [r for r in rlist if r not in pipes]
  deadline = None if timeout is None else _time.monotonic() + timeout
  while True:
    ready = [p for p in pipes if _pipe_state(p)]
    if others or wlist or xlist:
      r, w, x = _real_select(others, wlist, xlist, 0)
      ready += r
    else:
      w, x = [], []
    if ready or w or x:
      return ready, w, x
    if deadline is not None and _time.monotonic() >= deadline:
      return [], [], []
    _time.sleep(0.01)


_select.select = _select_with_pipes


# Requests Winakase does not let Omarchy's collectors make. Each sends a subscription's
# own sign-in token from a tool other than the vendor's:
# - Anthropic's terms allow a Claude Free/Pro/Max OAuth token only in Claude Code and
#   Claude.ai, so the Claude limits probe is refused;
# - GitHub's copilot_internal endpoint is internal and undocumented, and the Copilot
#   plan here may belong to an employer.
# The request never leaves the process: it fails as an HTTP 451 before any connection,
# an answer the collectors show as "limits unavailable" without retrying.
# Local usage (transcripts on disk) is still read and shown.
_BLOCKED = (
  ("api.anthropic.com", "/api/oauth/"),
  ("api.github.com", "/copilot_internal/"),
)

import urllib.request as _request

_urlopen = _request.urlopen


def _guarded_urlopen(url, *args, **kwargs):
  import email.message
  import urllib.error
  import urllib.parse
  full = url.full_url if isinstance(url, _request.Request) else str(url)
  parts = urllib.parse.urlsplit(full)
  for host, path in _BLOCKED:
    if parts.hostname == host and parts.path.startswith(path):
      raise urllib.error.HTTPError(full, 451, "blocked by Winakase", email.message.Message(), None)
  return _urlopen(url, *args, **kwargs)


_request.urlopen = _guarded_urlopen
