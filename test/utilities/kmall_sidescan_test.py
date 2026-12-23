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

BEAMS = 800
PIXELS = 1024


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


class Swath:
  """The soundings and seabed image samples in a #MRZ datagram."""

  def __init__(self, data, start):
    info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
    info_size, = struct.unpack_from('<H', data, info)
    sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
    receiver = info + info_size + sectors * sector_size
    receiver_size, self.main, _, self.size = struct.unpack_from('<4H', data, receiver)
    extra, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
    self.first = receiver + receiver_size + classes * class_size
    self.number = self.main + extra
    self.samples = self.first + self.number * self.size
    self.good = [data[self.first + i * self.size + 3] == 0 for i in range(self.number)]
    self.centers, self.counts = zip(*[struct.unpack_from('<2H', data, self.first + i * self.size + 116)
                                      for i in range(self.number)])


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

  def testGapAroundNadir(self):
    """Without the soundings around nadir there is no sidescan: the samples of the soundings beside the gap are not
    spread over it."""
    for distance in 100, 400:
      with self.subTest(distance=distance):
        run('mbset', '-F261', '-Iraw.mb261', '-PSSRECALCMODE:1', '-PBATHCUTDISTANCE:-%d:%d' % (distance, distance),
            '-POUTFILE:gap%d.mb261' % distance, cwd=self.dir)
        run('mbprocess', '-F261', '-Iraw.mb261', '-P', cwd=self.dir)
        os.remove(os.path.join(self.dir, 'raw.mb261.par'))
        places = [place for ping in self.pings('gap%d.mb261' % distance, '-NA', '-OM#bd') for _, _, place in ping]
        self.assertGreater(len(places), 2000)
        self.assertEqual([place for place in places if abs(place) < 0.9 * distance], [])


if __name__ == '__main__':
  unittest.main()
