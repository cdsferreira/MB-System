#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of the recalculation of KMALL (format 261) soundings by raytracing.

mbpreprocess works out a travel time and angles for each beam from the position and motion of the
vessel, and mbprocess traces the rays through the sound speed profile. With the profile of the sonar
and nothing else changed, the result must agree with the soundings of the sonar in the same file.
"""

import lzma
import math
import os
import struct
import subprocess
import tempfile
import unittest


# place of the beam angle relative to the receive array (degrees) in a sounding
BEAM_ANGLE = 72


def mean(values):
  values = list(values)
  return sum(values) / len(values)


def rms(values):
  return math.sqrt(mean(value * value for value in values))


def soundings(data):
  """Start of each sounding of the #MRZ datagrams."""
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    if kind == b'#MRZ':
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      sectors = struct.unpack_from('<2H', data, info + 92)
      receiver = info + struct.unpack_from('<H', data, info)[0] + sectors[0] * sectors[1]
      size_info, main, _, sounding_size = struct.unpack_from('<4H', data, receiver)
      extra, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
      for i in range(main + extra):
        yield receiver + size_info + classes * class_size + i * sounding_size
    start += size


class KmallRaytraceTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    cls.programs = os.path.abspath('../../src/utilities')
    cls.env = dict(os.environ)
    cls.env['PATH'] = cls.programs + os.pathsep + cls.env.get('PATH', '')

  def run_program(self, directory, program, *args):
    return subprocess.run([os.path.join(self.programs, program)] + list(args), cwd=directory, env=self.env, check=True,
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, universal_newlines=True).stdout

  def soundings(self, directory, name):
    """Longitude, latitude, depth and heading by ping and beam number."""
    table = self.run_program(directory, 'mblist', '-F261', '-I' + name, '-MA', '-ON#XYzH')
    rows = [line.split() for line in table.splitlines()]
    return {(int(row[0]), int(row[1])): [float(value) for value in row[2:]] for row in rows if row}

  def recalculate(self, name, change=lambda data: data):
    """Recalculate the soundings of a test file, which change() may alter first, with its own sound speed profile.
    Returns how much farther down, ahead and to starboard (m) each sounding is than that of the sonar, by ping and
    beam number."""
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with tempfile.TemporaryDirectory() as directory:
      with lzma.open(os.path.join(testdata, name)) as f, open(os.path.join(directory, 'line.kmall'), 'wb') as g:
        g.write(change(f.read()))
      self.run_program(directory, 'mbpreprocess', '--input=line.kmall', '--format=261')
      self.run_program(directory, 'mbsvplist', '-Iline.mb261', '-P')
      self.run_program(directory, 'mbset', '-Iline.mb261', '-PANGLEMODE:1')
      self.run_program(directory, 'mbprocess', '-Iline.mb261')
      sonar = self.soundings(directory, 'line.kmall')
      recalculated = self.soundings(directory, 'linep.mb261')
    self.assertEqual(sorted(sonar), sorted(recalculated))
    errors = {}
    for key, (lon, lat, depth, heading) in sonar.items():
      north = math.radians(recalculated[key][1] - lat) * 6371000.0
      east = math.radians(recalculated[key][0] - lon) * 6371000.0 * math.cos(math.radians(lat))
      ahead = (math.cos(math.radians(heading)), math.sin(math.radians(heading)))
      errors[key] = (recalculated[key][2] - depth, north * ahead[0] + east * ahead[1],
                     east * ahead[0] - north * ahead[1])
    # calculated again, not copied
    self.assertGreater(sum(abs(error[0]) > 0.001 for error in errors.values()), 0.8 * len(errors))
    return errors

  def testTransmitArrayBackwards(self):
    """One ping of the EM712 of R/V Falkor (too), 1900 m deep. The transmit array is mounted backwards (heading 180.08
    degrees), so its pitch of -0.18 degrees belongs to an axis that points aft. (Survey FKt260517, R2R fileset 171140,
    doi:10.7284/171140, CC0 1.0; datagrams as logged.)"""
    errors = self.recalculate('FKt260517_0002_cut.kmall.xz')
    self.assertEqual(len(errors), 584)
    self.assertLess(abs(mean(ahead for _, ahead, _ in errors.values())), 1.0)

  def testReceiveArrayBackwards(self):
    """The receive array of the same file described the other way round: heading turned by 180 degrees, and roll, pitch
    and the beam angles with the opposite sign. This is the same array, so the soundings stay the same."""
    def turn(data):
      forward, backward = b'R=-0.080;P=-0.020;H=0.080;', b'R=0.080;P=0.020;H=180.080;'
      self.assertEqual(data.count(forward), 1)
      data = bytearray(data.replace(forward, backward))
      for start in soundings(data):
        struct.pack_into('<f', data, start + BEAM_ANGLE, -struct.unpack_from('<f', data, start + BEAM_ANGLE)[0])
      return data

    errors = self.recalculate('FKt260517_0002_cut.kmall.xz')
    turned = self.recalculate('FKt260517_0002_cut.kmall.xz', turn)
    for key, error in errors.items():
      for value, value_turned in zip(error, turned[key]):
        self.assertAlmostEqual(value, value_turned, delta=0.02)


if __name__ == '__main__':
  unittest.main()
