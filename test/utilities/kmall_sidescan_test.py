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
    for line in run('mblist', '-F71' if name.endswith(('.ffa', '.ffs')) else '-F261', '-I' + name, *options,
                    cwd=self.dir).splitlines():
      values = [float(v) for v in line.split()]
      pings.setdefault(values[0], []).append(values[1:])
    return [pings[time] for time in sorted(pings)]

  def check_filter(self, name, kind, option, calculate, delta):
    """Compares the output of mbfilter for the amplitudes (kind 1) or the sidescan (kind 2) with calculate(level,
    window) for each beam or pixel. The window holds the levels of the beam or pixel and of the 10 to each side of it
    in the same swath, in ascending order."""
    run('mbfilter', '-F261', '-I' + name, '-A%d' % kind, option, cwd=self.dir)
    columns, swath = (('-MA', '-OM#B'), BEAMS) if kind == 1 else (('-NA', '-OM#b'), PIXELS)
    levels, filtered = [[{int(number): level for number, level in ping} for ping in self.pings(file, *columns)]
                        for file in (name, name + ('.ffa' if kind == 1 else '.ffs'))]
    self.assertEqual([sorted(ping) for ping in filtered], [sorted(ping) for ping in levels])
    for ping, result in zip(levels, filtered):
      for number, level in ping.items():
        window = sorted(ping[i] for i in range(number - 10, number + 11) if i in ping and i // swath == number // swath)
        self.assertAlmostEqual(result[number], calculate(level, window), delta=delta, msg='number %d' % number)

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

  def testPlaceOfTheSamples(self):
    """The first, middle and last seabed image sample of a sounding: the samples run from the inside to the outside
    of the swath, the middle one lies at the sounding, the others between it and the soundings next to it."""
    data = bytearray(self.data)
    distances = [{int(beam): distance for beam, distance in ping} for ping in self.pings('raw.mb261', '-MA', '-OM#D')]
    expected = []
    for number, (start, _) in enumerate(datagrams(data, b'#MRZ')):
      swath = Swath(data, start)
      ping, fan = divmod(number, 2)
      struct.pack_into('<%dh' % sum(swath.counts), data, swath.samples, *[-400] * sum(swath.counts))
      expected.append([])
      for i in range(20, swath.main, 20):
        if not all(swath.good[i - 1:i + 2]):
          continue
        left, here, right = [distances[ping][fan * BEAMS + j] for j in (i - 1, i, i + 1)]
        inside, outside = (right, left) if here < 0.0 else (left, right)
        sample, limits = [(0, (inside, here)), (swath.centers[i] - 1, (here, here)),
                          (swath.counts[i] - 1, (here, outside))][i // 20 % 3]
        struct.pack_into('<h', data, swath.samples + 2 * (sum(swath.counts[:i]) + sample), -100)
        expected[-1].append(sorted(limits))
      self.assertGreater(len(expected[-1]), 30)
    self.preprocess('marked', data)
    found = [[], [], [], []]
    for ping, pixels in enumerate(self.pings('marked.mb261', '-NA', '-OM#bD')):
      size = pixels[1][2] - pixels[0][2]
      for pixel, level, distance in pixels:
        if level > -39.99:
          found[2 * ping + int(pixel) // PIXELS].append(distance)
    for places, limits in zip(found, expected):
      self.assertEqual(len(places), len(limits))
      for distance, (low, high) in zip(places, sorted(limits)):
        self.assertGreater(distance, low - 0.51 * size)
        self.assertLess(distance, high + 0.51 * size)

  def testStripReachesTheOutermostSounding(self):
    """The sidescan of each swath reaches to its outermost good soundings, also where they lie at larger angles than
    the sector edges in the file and the median depth give, as on a slope."""
    data = bytearray(self.data)
    for start, _ in datagrams(data, b'#MRZ'):
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      struct.pack_into('<2f', data, info + 44, 60.0, -60.0)  # sector edges, port and starboard (degrees)
    self.preprocess('edge', data)
    for soundings, pixels in zip(self.pings('edge.mb261', '-MA', '-OM#D'), self.pings('edge.mb261', '-NA', '-OM#bD')):
      for fan in 0, 1:
        beams = [distance for beam, distance in soundings if beam // BEAMS == fan]
        strip = [distance for pixel, _, distance in pixels if pixel // PIXELS == fan]
        self.assertLess(min(beams), -2200.0)
        self.assertLessEqual(min(strip), min(beams) + 5.0)
        self.assertGreaterEqual(max(strip), max(beams) - 5.0)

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

  def testInterpolation(self):
    """SSINTERPOLATE:5 fills the gaps of up to 5 pixels in the sidescan of each swath, and changes no other pixel."""
    values = {}
    for pixels in 0, 5:
      run('mbset', '-F261', '-Iraw.mb261', '-PSSRECALCMODE:1', '-PSSINTERPOLATE:%d' % pixels, '-POUTFILE:raw%dp.mb261' % pixels,
          cwd=self.dir)
      run('mbprocess', '-F261', '-Iraw.mb261', '-N', cwd=self.dir)
      values[pixels] = [{int(pixel): level for pixel, level in ping}
                        for ping in self.pings('raw%dp.mb261' % pixels, '-NA', '-OM#b')]
    for before, after in zip(values[0], values[5]):
      gaps = []
      for first, last in zip(sorted(before), sorted(before)[1:]):
        if first // PIXELS == last // PIXELS and 1 < last - first <= 6:
          gaps += range(first + 1, last)
      self.assertGreater(len(gaps), 0)
      self.assertEqual(sorted(set(after) - set(before)), gaps)
      self.assertEqual({pixel: after[pixel] for pixel in before}, before)

  def testDamagedSidescanRecord(self):
    """A sidescan record with an impossible number of pixels or swaths does not harm the soundings and the other pings."""
    with open(os.path.join(self.dir, 'raw.mb261'), 'rb') as f:
      data = f.read()
    start = [start for start, _ in datagrams(data, b'#XMS')][0]
    self.assertEqual(struct.unpack_from('<2i', data, start + 28), (2 * PIXELS, 2))
    soundings = self.pings('raw.mb261', '-MA', '-OM#zD')
    pixels = self.pings('raw.mb261', '-NA', '-OM#bD')
    for place, values in (28, (5000, -1, 2**31 - 1)), (32, (10**9, -7)):
      for value in values:
        with self.subTest(place=place, value=value):
          damaged = bytearray(data)
          struct.pack_into('<i', damaged, start + place, value)
          with open(os.path.join(self.dir, 'damaged.mb261'), 'wb') as f:
            f.write(damaged)
          self.assertEqual(self.pings('damaged.mb261', '-MA', '-OM#zD'), soundings)
          self.assertEqual(self.pings('damaged.mb261', '-NA', '-OM#bD')[-1], pixels[-1])

  def testAveragedPings(self):
    """The averages of the pixels of two pings leave out the pixels without a value."""
    averages = {}
    for ping in self.pings('raw.mb261', '-NA', '-OM#b'):
      for pixel, level in ping:
        averages.setdefault(pixel, []).append(level)
    self.assertGreater(len([levels for levels in averages.values() if len(levels) == 1]), 50)
    text = run('mbhistogram', '-F261', '-Iraw.mb261', '-P2', '-D-100/0', '-N101', cwd=self.dir)
    histogram = {float(row[0]): float(row[1]) for row in map(str.split, text.splitlines()) if len(row) == 2}
    self.assertEqual(sum(histogram.values()), len(averages))
    mean = sum(level * number for level, number in histogram.items()) / len(averages)
    self.assertAlmostEqual(mean, sum(sum(levels) / len(levels) for levels in averages.values()) / len(averages), delta=0.1)

  def testFilterWindow(self):
    """The window of the filters of mbfilter ends at the edge of a swath."""
    data = bytearray(self.data)
    for number, (start, _) in enumerate(datagrams(data, b'#MRZ')):
      swath = Swath(data, start)
      for i in range(swath.number):
        # the reflectivities of the first swath are -10 dB, and those of the second one -40 dB
        struct.pack_into('<2f', data, swath.first + i * swath.size + 48, *[-10.0 if number % 2 == 0 else -40.0] * 2)
    self.preprocess('levels', data)
    self.check_filter('levels.mb261', 1, '-S1/21/1/1', lambda level, window: sum(window) / len(window), 1.0)

  def testFilterOffset(self):
    """mbfilter adds the offset of a high-pass filter to the pixels with a value only."""
    self.check_filter('raw.mb261', 2, '-D1/21/1/1', lambda level, window: level - sum(window) / len(window) + 1000.0, 0.2)

  def testFilterMedianHighPass(self):
    """The median high-pass filter of mbfilter gives the difference of each pixel to the median around it."""
    self.check_filter('raw.mb261', 2, '-D3/21/1/1/0', lambda level, window: level - window[len(window) // 2], 0.02)


if __name__ == '__main__':
  unittest.main()
