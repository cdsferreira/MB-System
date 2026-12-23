#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of what the programs give for Kongsberg KMALL (format 261) data, compared with the data.

The test file has two pings of an EM304 (NOAA Ship Okeanos Explorer, survey EX2101), each
with two swaths of 800 beams.
"""

import lzma
import math
import os
import re
import struct
import subprocess
import tempfile
import unittest


def run(*args, cwd, check=True):
  """Runs a program of the build and returns what it prints. The programs that it starts are also those of the build."""
  programs = os.path.abspath('../../src/utilities')
  env = dict(os.environ, PATH=programs + os.pathsep + os.environ.get('PATH', ''))
  process = subprocess.run([os.path.join(programs, args[0])] + list(args[1:]), cwd=cwd, env=env,
                           capture_output=True, text=True, errors='replace')
  if check and process.returncode:
    raise AssertionError('%s failed (%d): %s' % (' '.join(args), process.returncode, process.stderr[-1000:]))
  return process.stdout


class KmallProgramsTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    tmp = tempfile.TemporaryDirectory()
    cls.addClassCleanup(tmp.cleanup)
    cls.dir = tmp.name
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, 'EX2101_0351_cut.kmall.xz')) as f:
      cls.data = f.read()
    with open(os.path.join(cls.dir, 'raw.kmall'), 'wb') as f:
      f.write(cls.data)
    run('mbpreprocess', '--input=raw.kmall', '--format=261', cwd=cls.dir)

  def rows(self, *args):
    """The numbers in each line that a program prints."""
    return [[float(v) for v in line.split()] for line in run(*args, cwd=self.dir).splitlines()]

  def testMbinfoDepth(self):
    """The depths at the start and end of a file are those of the good sounding nearest to the track."""
    nearest = {}
    for time, distance, depth in self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OMDz'):
      if time not in nearest or abs(distance) < abs(nearest[time][0]):
        nearest[time] = (distance, depth)
    self.assertEqual(len(nearest), 2)
    depths = [nearest[time][1] for time in sorted(nearest)]
    text = run('mbinfo', '-F261', '-Iraw.mb261', cwd=self.dir)
    self.assertEqual([float(v) for v in re.findall(r' Depth: +(\S+) meters', text)], depths)

  def testMbinfoDepthWithoutSoundings(self):
    """A last ping without soundings does not change the depth at the end."""
    data = bytearray(self.data)
    pings = []
    start = 0
    while start < len(data):
      size, kind = struct.unpack_from('<I4s', data, start)
      if kind == b'#MRZ':
        pings.append(start)
      start += size
    for start in pings[-2:]:  # both swaths of the last ping
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      info_size, = struct.unpack_from('<H', data, info)
      sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
      receiver = info + info_size + sectors * sector_size
      receiver_size, number, _, sounding_size = struct.unpack_from('<4H', data, receiver)
      for i in range(number):
        data[receiver + receiver_size + i * sounding_size + 3] = 2  # type of detection: rejected
    with open(os.path.join(self.dir, 'lost.kmall'), 'wb') as f:
      f.write(data)
    text = run('mbinfo', '-F261', '-Ilost.kmall', cwd=self.dir)
    first, last = [float(v) for v in re.findall(r' Depth: +(\S+) meters', text)]
    self.assertGreater(first, 890.0)
    self.assertGreater(last, 890.0)


if __name__ == '__main__':
  unittest.main()
