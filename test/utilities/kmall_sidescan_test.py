#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of the sidescan that mbpreprocess and mbprocess make from the seabed image samples of
Kongsberg KMALL (format 261) data.

The test file has two pings of an EM304 (NOAA Ship Okeanos Explorer, survey EX2101), each
with two swaths of 800 beams. The sidescan of a ping has 2048 pixels, 1024 for each swath.
"""

import lzma
import os
import struct
import subprocess
import tempfile
import unittest


def run(*args, cwd):
  """Runs a program of the build and returns what it prints. The programs that it starts are also those of the build."""
  programs = os.path.abspath('../../src/utilities')
  env = dict(os.environ, PATH=programs + os.pathsep + os.environ.get('PATH', ''))
  process = subprocess.run([os.path.join(programs, args[0])] + list(args[1:]), cwd=cwd, env=env,
                           capture_output=True, text=True, errors='replace')
  if process.returncode:
    raise AssertionError('%s failed (%d): %s' % (' '.join(args), process.returncode, process.stderr[-1000:]))
  return process.stdout


def datagrams(data, kind):
  """The start and size of each datagram of a kind."""
  start = 0
  while start < len(data):
    size, name = struct.unpack_from('<I4s', data, start)
    if name == kind:
      yield start, size
    start += size


class KmallSidescanTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    tmp = tempfile.TemporaryDirectory()
    cls.addClassCleanup(tmp.cleanup)
    cls.dir = tmp.name
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, 'EX2101_0351_cut.kmall.xz')) as f:
      cls.data = f.read()
    cls.preprocess('raw', cls.data)

  @classmethod
  def preprocess(cls, name, data):
    """Writes a .kmall file and runs mbpreprocess on it."""
    with open(os.path.join(cls.dir, name + '.kmall'), 'wb') as f:
      f.write(data)
    run('mbpreprocess', '--input=' + name + '.kmall', '--format=261', cwd=cls.dir)

  def pings(self, name, *options):
    """Rows of mblist for the beams or pixels of a file, by ping."""
    pings = {}
    for line in run('mblist', '-F261', '-I' + name, *options, cwd=self.dir).splitlines():
      values = [float(v) for v in line.split()]
      pings.setdefault(values[0], []).append(values[1:])
    return [pings[time] for time in sorted(pings)]

  def testManySoundings(self):
    """Sidescan of pings with four swaths of 800 beams, as from a sonar with two heads and two swaths."""
    data = bytearray()
    later = []
    end = 0
    for start, size in datagrams(self.data, b'#MRZ'):
      data += self.data[end:start]
      end = start + size
      swath = bytearray(self.data[start:end])
      self.assertEqual(swath[28], 2)
      swath[28] = 4  # swaths (receiver fans) of the ping
      data += swath
      swath[29] += 2  # number of the swath
      later.append(bytes(swath))
      if len(later) == 2:
        data += b''.join(later)
        later = []
    data += self.data[end:]
    self.preprocess('many', data)
    pings = self.pings('many.mb261', '-MA', '-OM#z')
    self.assertEqual(len(pings), 2)
    for soundings in pings:
      self.assertGreater(len(soundings), 3000)
    # the added swaths are copies of the others, so the averages in the pixels are the same
    self.assertEqual(self.pings('many.mb261', '-NA', '-OM#bD'), self.pings('raw.mb261', '-NA', '-OM#bD'))


if __name__ == '__main__':
  unittest.main()
