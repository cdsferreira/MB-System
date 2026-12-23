#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of mbpreprocess with KMALL (format 261) pings that the motion data do not cover.

The sonar logs the position and the heading of the vessel at the time of each swath (#MRZ).
mbpreprocess replaces them by values interpolated from the motion data (#SKM). A swath before
the first or after the last motion sample, or between two samples more than 2 s apart, must
keep the logged values. Roll and pitch are not logged: without motion samples, or between two
samples more than 0.5 s apart, mbpreprocess calculates them from the soundings that the sonar
stored (see also kmall_raytrace_test.py), and must say for how many pings. The data are two
pings of an EM 304 (NOAA Ship Okeanos Explorer, cruise
EX2101, whole datagrams copied from the raw file), each with two swaths. As usual, the first
ping is older than the motion data of the file, by 2 s; the ship sails 8.5 m in this time.
"""

import lzma
import math
import os
import struct
import subprocess
import tempfile
import unittest

# places of the heading (float) and of latitude and longitude (double) in a #MRZ datagram,
# and of the number of the motion sensor (byte) in a #SKM datagram
HEADING, POSITION, SENSOR = 132, 160, 22


def datagrams(data):
  """Start, size, kind and time (s) of each datagram of a KMALL or format 261 file."""
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    seconds, nanoseconds = struct.unpack_from('<II', data, start + 12)
    yield start, size, kind, seconds + 1e-9 * nanoseconds
    start += size


def samples(data, start):
  """Places of the times of the motion samples of the #SKM datagram at start."""
  info_size, _, _, _, number, size = struct.unpack_from('<HBBHHH', data, start + 20)
  return [start + 20 + info_size + i * size + 8 for i in range(number)]


def later(data, delay):
  """The KMALL file with its data recorded later, by delay(kind of datagram, number of motion sensor) seconds."""
  data = bytearray(data)
  for start, _, kind, _ in datagrams(bytes(data)):
    for place in [start + 12] + (samples(data, start) if kind == b'#SKM' else []):
      seconds, nanoseconds = struct.unpack_from('<II', data, place)
      time = seconds * 10**9 + nanoseconds + round(delay(kind, data[start + SENSOR]) * 1e9)
      struct.pack_into('<II', data, place, *divmod(time, 10**9))
  return bytes(data)


def swaths(data):
  """Heading, latitude and longitude of each swath, in time order."""
  mrz = sorted((time, start) for start, _, kind, time in datagrams(data) if kind == b'#MRZ')
  return [struct.unpack_from('<f', data, start + HEADING) + struct.unpack_from('<dd', data, start + POSITION)
          for _, start in mrz]


def azimuths(data):
  """Azimuth (degrees, from the heading of the swath) of each beam of each swath (#XMT), in time order."""
  beams = []
  for _, start in sorted((time, start) for start, _, kind, time in datagrams(data) if kind == b'#XMT'):
    info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
    size, sounding_size = struct.unpack_from('<HH', data, info)
    number = struct.unpack_from('<i', data, info + 56)[0]
    beams.append([struct.unpack_from('<f', data, info + size + i * sounding_size + 12)[0] for i in range(number)])
  return beams


def distance(swath, other):
  """Horizontal distance (m) between the positions of two swaths."""
  north, east = (math.radians(a - b) * 6371000.0 for a, b in zip(swath[1:], other[1:]))
  return math.hypot(north, east * math.cos(math.radians(swath[1])))


class KmallFirstpingTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    cls.programs = os.path.abspath('../../src/utilities')
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    with lzma.open(os.path.join(testdata, 'mb261', 'EX2101_0351_cut.kmall.xz')) as f:
      cls.kmall = f.read()
    cls.logged = swaths(cls.kmall)
    cls.start = min(time for _, _, kind, time in datagrams(cls.kmall) if kind == b'#MRZ')

  def preprocess(self, *files, options=(), tables=(), read=swaths):
    """Run mbpreprocess on a datalist of KMALL files: the swaths (or what read gives) of each output file, and
    the messages."""
    env = dict(os.environ)
    env['PATH'] = self.programs + os.pathsep + env.get('PATH', '')
    names = ['file%d.kmall' % i for i in range(len(files))]
    with tempfile.TemporaryDirectory() as directory:
      for name, content in zip(names, files):
        with open(os.path.join(directory, name), 'wb') as f:
          f.write(content)
      for name, rows in tables:
        with open(os.path.join(directory, name), 'w') as f:
          f.write(''.join(' '.join('%.6f' % value for value in row) + '\n' for row in rows))
      with open(os.path.join(directory, 'list.mb-1'), 'w') as f:
        f.write(''.join('%s 261\n' % name for name in names))
      program = [os.path.join(self.programs, 'mbpreprocess'), '--input=list.mb-1', '--format=-1']
      messages = subprocess.run(program + list(options), cwd=directory, env=env, check=True, stdout=subprocess.DEVNULL,
                                stderr=subprocess.PIPE, universal_newlines=True).stderr
      outputs = []
      for name in names:
        with open(os.path.join(directory, name.replace('.kmall', '.mb261')), 'rb') as f:
          outputs.append(read(f.read()))
    return outputs, messages

  def checkFromSamples(self, swath, logged):
    """The swath has the values of the motion data of its own time: almost those logged by the sonar."""
    self.assertNotEqual(swath, logged)
    self.assertLess(distance(swath, logged), 0.1)
    self.assertLess(abs(swath[0] - logged[0]), 0.2)

  def testBeforeFirstSample(self):
    (output,), messages = self.preprocess(self.kmall)
    self.assertEqual(output[:2], self.logged[:2])
    for swath, logged in zip(output[2:], self.logged[2:]):
      self.checkFromSamples(swath, logged)
    self.assertIn('Warning: 1 of 2 survey records of file0.kmall are not covered by attitude data', messages)
    self.assertNotIn('no attitude data', messages)

  def testNoSamples(self):
    """A file without motion data keeps all positions and headings, and a warning says that it has no attitude data."""
    (output,), messages = self.preprocess(b''.join(self.kmall[start:start + size]
                                                   for start, size, kind, _ in datagrams(self.kmall) if kind != b'#SKM'))
    self.assertEqual(output, self.logged)
    self.assertIn('Warning: no attitude data were found for file0.kmall', messages)

  def testHeadingOfBeams(self):
    """Motion data that start between the transmission and the echoes of the second ping: its beams are sent with the
    logged heading and received with that of the samples, so logged headings 5 degrees higher turn them by 5 degrees
    (the beams next to the vertical, which turn most, a little less because of the motion of the arrays). But not if the
    file has a sound speed profile: then these beams point to the soundings of the sonar whatever the heading."""
    for profile, expected in ((False, 5.0), (True, 0.0)):
      with self.subTest(profile=profile):
        kmall = bytearray(later(b''.join(self.kmall[start:start + size] for start, size, kind, _ in datagrams(self.kmall)
                                         if profile or kind != b'#SVP'),
                                lambda kind, sensor: 3.0 if kind == b'#SKM' else 0.0))
        (before,), messages = self.preprocess(bytes(kmall), read=azimuths)
        self.assertEqual('beams are calculated from' in messages, profile)
        self.assertEqual('are unreliable' in messages.replace('\n', ' '), not profile)
        for start, _, kind, _ in datagrams(bytes(kmall)):
          if kind == b'#MRZ':
            struct.pack_into('<f', kmall, start + HEADING, struct.unpack_from('<f', kmall, start + HEADING)[0] + 5.0)
        (after,), _ = self.preprocess(bytes(kmall), read=azimuths)
        turns = [max(abs(math.remainder(new - old, 360.0)) for new, old in zip(*beams)) for beams in zip(after, before)]
        self.assertEqual(len(turns), 4)
        for turn in turns[2:]:
          self.assertAlmostEqual(turn, expected, delta=0.2)

  def testMissingSamples(self):
    """The second ping, 4.4 s after the first, without the #SKM datagrams that start in these seconds: it is after
    the last sample, in a gap of 2.04 s, and in a gap of 1.02 s, over which position and heading are interpolated, but
    not roll and pitch."""
    for first, last, covered in ((3.3, 9.0, False), (3.0, 5.0, False), (3.5, 4.2, True)):
      with self.subTest(first=first, last=last):
        kmall = b''.join(self.kmall[start:start + size] for start, size, kind, time in datagrams(self.kmall)
                         if kind != b'#SKM' or not first < time - self.start < last)
        (output,), messages = self.preprocess(kmall)
        self.assertEqual(output[:2], self.logged[:2])
        for swath, logged in zip(output[2:], self.logged[2:]):
          if covered:
            self.checkFromSamples(swath, logged)
          else:
            self.assertEqual(swath, logged)
        self.assertIn('Warning: 2 of 2 survey records of file0.kmall are not covered by attitude data', messages)

  def testFileBefore(self):
    """The first ping of a file uses the motion data of the file before it if they reach it, but not over a gap."""
    for seconds, covered in ((4, True), (10, False)):
      with self.subTest(seconds=seconds):
        (first, second), messages = self.preprocess(self.kmall, later(self.kmall, lambda kind, sensor: seconds))
        self.assertEqual(first[:2], self.logged[:2])
        self.assertIn('Warning: 1 of 2 survey records of file0.kmall are not covered by attitude data', messages)
        for swath, logged in zip(second[:2], self.logged[:2]):
          if covered:
            self.assertGreater(distance(swath, logged), 10.0)
          else:
            self.assertEqual(swath, logged)
        self.assertEqual('survey records of file1.kmall are not covered' in messages, not covered)

  def testEachSwath(self):
    """Motion data that start between the two swaths of the first ping are used for the second one only."""
    first = {}
    for start, _, kind, _ in datagrams(self.kmall):
      if kind == b'#SKM':
        seconds, nanoseconds = struct.unpack_from('<II', self.kmall, samples(self.kmall, start)[0])
        first.setdefault(self.kmall[start + SENSOR], seconds + 1e-9 * nanoseconds)
    kmall = later(self.kmall, lambda kind, sensor: self.start + 0.04 - first[sensor] if kind == b'#SKM' else 0.0)
    (output,), _ = self.preprocess(kmall)
    self.assertEqual(output[0], self.logged[0])
    self.assertNotEqual(output[1][0], self.logged[1][0])
    self.assertGreater(distance(output[1], self.logged[1]), 1.0)

  def testUnavailablePosition(self):
    """A swath whose position the sonar marked as unavailable (200 degrees) gets that of the first motion sample."""
    kmall = bytearray(self.kmall)
    for start, _, kind, time in datagrams(self.kmall):
      if kind == b'#MRZ' and time < self.start + 1.0:
        struct.pack_into('<dd', kmall, start + POSITION, 200.0, 200.0)
    (output,), _ = self.preprocess(bytes(kmall))
    for swath, logged in zip(output[:2], self.logged[:2]):
      self.assertEqual(swath[0], logged[0])
      self.assertLess(distance(swath, logged), 20.0)

  def testFilesGivenByOptions(self):
    """Navigation and heading of files given by options are used for all pings; those before the first value get it."""
    tables = (('nav.txt', ((self.start + 3.0, -78.60, 28.50), (self.start + 6.0, -78.50, 28.60))),
              ('heading.txt', ((self.start + 3.0, 70.0), (self.start + 6.0, 73.0))))
    options = ['--nav-file=nav.txt', '--nav-file-format=1', '--heading-file=heading.txt', '--heading-file-format=1']
    (output,), _ = self.preprocess(self.kmall, options=options, tables=tables)
    for swath in output[:2]:
      self.assertLess(distance(swath, (70.0, 28.50, -78.60)), 0.1)
      self.assertLess(abs(swath[0] - 70.0), 0.2)
    for swath in output[2:]:
      self.assertTrue(70.0 < swath[0] < 73.0 and 28.50 < swath[1] < 28.60 and -78.60 < swath[2] < -78.50, swath)


if __name__ == '__main__':
  unittest.main()
