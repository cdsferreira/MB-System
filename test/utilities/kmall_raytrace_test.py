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


def datagrams(data):
  """Start, size and kind of each datagram."""
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    yield start, size, kind
    start += size


def soundings(data):
  """Start of each sounding of the #MRZ datagrams."""
  for start, _, kind in datagrams(data):
    if kind == b'#MRZ':
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      sectors = struct.unpack_from('<2H', data, info + 92)
      receiver = info + struct.unpack_from('<H', data, info)[0] + sectors[0] * sectors[1]
      size_info, main, _, sounding_size = struct.unpack_from('<4H', data, receiver)
      extra, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
      for i in range(main + extra):
        yield receiver + size_info + classes * class_size + i * sounding_size


def longitudes(data):
  """Place of each longitude of the vessel: of swaths (#MRZ), motion samples (#SKM) and positions (#SPO, #CPO)."""
  for start, _, kind in datagrams(data):
    if kind == b'#MRZ':
      yield start + 24 + struct.unpack_from('<H', data, start + 24)[0] + 132
    elif kind == b'#SKM':
      size_info, _, _, number, size = struct.unpack_from('<5H', data, start + 20)
      for i in range(number):
        yield start + 20 + size_info + i * size + 28
    elif kind in (b'#SPO', b'#CPO'):
      yield start + 20 + struct.unpack_from('<H', data, start + 20)[0] + 20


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
    """Longitude, latitude, depth, heading, acrosstrack and alongtrack distance by ping and beam number."""
    table = self.run_program(directory, 'mblist', '-F261', '-I' + name, '-MA', '-ON#XYzHDE')
    rows = [line.split() for line in table.splitlines()]
    return {(int(row[0]), int(row[1])): [float(value) for value in row[2:]] for row in rows if row}

  def process(self, name, change=lambda data: data, options=()):
    """Soundings of a test file, which change() may alter first, and those recalculated with its own sound speed
    profile. The options are for mbpreprocess."""
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with tempfile.TemporaryDirectory() as directory:
      open_file = lzma.open if name.endswith('.xz') else open
      with open_file(os.path.join(testdata, name), 'rb') as f, open(os.path.join(directory, 'line.kmall'), 'wb') as g:
        g.write(change(f.read()))
      self.run_program(directory, 'mbpreprocess', '--input=line.kmall', '--format=261', *options)
      self.run_program(directory, 'mbsvplist', '-Iline.mb261', '-P')
      self.run_program(directory, 'mbprocess', '-Iline.mb261')
      return self.soundings(directory, 'line.kmall'), self.soundings(directory, 'linep.mb261')

  def recalculate(self, name, change=lambda data: data, options=()):
    """How much farther down, ahead and to starboard (m) each recalculated sounding is than that of the sonar, by ping
    and beam number."""
    sonar, recalculated = self.process(name, change, options)
    self.assertEqual(sorted(sonar), sorted(recalculated))
    errors = {}
    for key, (lon, lat, depth, heading, _, _) in sonar.items():
      north = math.radians(recalculated[key][1] - lat) * 6371000.0
      east = math.radians(recalculated[key][0] - lon) * 6371000.0 * math.cos(math.radians(lat))
      ahead = (math.cos(math.radians(heading)), math.sin(math.radians(heading)))
      errors[key] = (recalculated[key][2] - depth, north * ahead[0] + east * ahead[1],
                     east * ahead[0] - north * ahead[1])
    # calculated again, not copied
    self.assertGreater(sum(abs(error[0]) > 0.001 for error in errors.values()), 0.8 * len(errors))
    return errors

  def compareAcrossDateLine(self, name, change):
    """Add the same change to all longitudes of a test file, such that the vessel crosses 180 degrees. All soundings,
    those of the sonar and the recalculated ones, must be as far from the vessel as before."""
    def wrap(longitude):
      return (longitude + 180.0) % 360.0 - 180.0

    def move(data):
      data = bytearray(data)
      for place in longitudes(data):
        longitude = struct.unpack_from('<d', data, place)[0]
        if longitude != 0.0:  # a sensor without positions
          struct.pack_into('<d', data, place, wrap(longitude + change))
      return data

    for soundings_before, soundings_after in zip(self.process(name), self.process(name, move)):
      self.assertEqual(sorted(soundings_before), sorted(soundings_after))
      for key, before in soundings_before.items():
        after = soundings_after[key]
        self.assertAlmostEqual(wrap(after[0] - change), before[0], delta=1e-6)
        for value_before, value_after in zip(before[1:], after[1:]):
          self.assertAlmostEqual(value_after, value_before, delta=0.02)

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

  def testMotionDuringPing(self):
    """While the ping of the same file is out, the vessel sinks by 2.2 m, drifts and pitches by 2.6 degrees. The depths
    count half of the vertical way of the arrays between transmission and reception, not all of it."""
    errors = self.recalculate('FKt260517_0002_cut.kmall.xz')
    self.assertLess(rms(down for down, _, _ in errors.values()), 0.1)
    self.assertLess(rms(starboard for _, _, starboard in errors.values()), 0.15)

  def testDateLineDuringPing(self):
    """The vessel of the same file crosses 180 degrees 1.3 s after the ping is sent, before the echoes come back."""
    self.compareAcrossDateLine('FKt260517_0002_cut.kmall.xz', 217.657715)

  def testSecondSwath(self):
    """The second of two dual swath pings of the EM304 of NOAA Ship Okeanos Explorer (cruise EX2101, public domain),
    900 m deep. The second swath is sent 0.07 s after the first one and 0.3 m farther ahead. Only the inner beams are
    compared, because the motion data in this file end before the echoes of the outer ones come back."""
    errors = self.recalculate('EX2101_0351_cut.kmall.xz')
    first = [errors[508, beam] for beam in range(250, 550)]
    second = [errors[508, beam] for beam in range(800 + 250, 800 + 550)]
    self.assertAlmostEqual(mean(ahead for _, ahead, _ in first), mean(ahead for _, ahead, _ in second), delta=0.1)
    self.assertLess(rms(down for down, _, _ in first + second), 0.1)

  def testDateLineBetweenSwaths(self):
    """The vessel of the same file crosses 180 degrees between the first and the second swath of a ping."""
    self.compareAcrossDateLine('EX2101_0351_cut.kmall.xz', 258.6609721)

  def testDepthSensorWithoutDepths(self):
    """A depth sensor added to the installation text of the EM712 file, without depths measured by it. This changes
    nothing, and the active motion sensor keeps its number, which is 5."""
    def add_sensor(data):
      size = struct.unpack_from('<I', data)[0]
      self.assertEqual(data[4:8], b'#IIP')
      text = data[22:size - 4].replace(b'DPHI:U=NOT_SET', b'DPHI:X=-10.000;Y=2.000;Z=3.000;D=0.000;U=ACTIVE')
      self.assertGreater(len(text), size - 26)
      size_changed = struct.pack('<I', len(text) + 26)
      return size_changed + data[4:20] + struct.pack('<H', len(text) + 2) + text + size_changed + data[size:]

    errors = self.recalculate('FKt260517_0002_cut.kmall.xz')
    with_sensor = self.recalculate('FKt260517_0002_cut.kmall.xz', add_sensor, ('--attitude-sensor=5', '--heading-sensor=5'))
    for key, error in errors.items():
      for value, value_with_sensor in zip(error, with_sensor[key]):
        self.assertAlmostEqual(value, value_with_sensor, delta=0.02)

  def testAngleMode(self):
    """One ping of the EM304 of NOAA Ship Okeanos Explorer (cruise EX2401, public domain), 4700 m deep. The sound speed
    measured at the sonar is 0.21 m/s below that of the profile, and the beam angles belong to the measured one. The
    vessel sails about 30 m while the ping is out, so the depths also show that the offset of the arrays is not only a
    first approximation for small ways (0.04 m)."""
    errors = self.recalculate('0367_20240503_073513_EX2401_MB.snipped.kmall')
    outer = [error[0] for (_, beam), error in errors.items() if not 60 < beam < max(errors)[1] - 60]
    self.assertLess(abs(mean(outer)), 0.1)
    self.assertLess(abs(mean(down for down, _, _ in errors.values())), 0.02)


if __name__ == '__main__':
  unittest.main()
