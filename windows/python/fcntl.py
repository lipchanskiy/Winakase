"""fcntl for Omarchy's Python helpers on Windows: just the advisory locks they take.

flock() maps to msvcrt's byte-range lock on the file's first byte, which is the
same "one holder at a time" the collectors rely on. Anything else they never call.
"""

import msvcrt
import os
import time

LOCK_SH = 1
LOCK_EX = 2
LOCK_NB = 4
LOCK_UN = 8


def _fd(f):
  return f if isinstance(f, int) else f.fileno()


def flock(f, operation):
  fd = _fd(f)
  pos = os.lseek(fd, 0, os.SEEK_CUR)
  try:
    os.lseek(fd, 0, os.SEEK_SET)
    if operation & LOCK_UN:
      try:
        msvcrt.locking(fd, msvcrt.LK_UNLCK, 1)
      except OSError:
        pass
      return
    if operation & LOCK_NB:
      msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
      return
    while True:
      try:
        msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
        return
      except OSError:
        time.sleep(0.05)
  finally:
    os.lseek(fd, pos, os.SEEK_SET)


def lockf(f, operation, *args):
  flock(f, operation)
