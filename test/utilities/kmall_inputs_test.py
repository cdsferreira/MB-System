#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of the choice of the sensors, and of navigation, attitude and depth given by the user, for KMALL (format 261)
data in mbpreprocess and mbprocess.

The right values are those the sonar logged itself (#MRZ), or those of the motion samples (#SKM) with the angular
offsets of their sensor (ATTI lines of the installation datagram), which are added to the logged angles. The data are
whole datagrams copied from two raw files: two pings of an EM 304 with two swaths each (NOAA Ship Okeanos Explorer,
cruise EX2101), which takes heading, roll, pitch and heave from one motion sensor (U=ACTIVE_EM) and the velocity from
another one (U=ACTIVE_VEL), and one ping of an EM 712 (R/V Falkor (too), cruise FKt260517) with two motion sensors.
"""

import collections
import lzma
import math
import os
import re
import struct
import subprocess
import tempfile
import unittest

# places in a #MRZ datagram of the heading, the depth of the transducer (floats) and latitude and longitude (doubles)
HEADING, DEPTH, POSITION = 132, 140, 160

Swath = collections.namedtuple('Swath', 'time heading depth latitude longitude')
Ping = collections.namedtuple('Ping', 'time longitude latitude depth heading speed roll pitch heave')
Beam = collections.namedtuple('Beam', 'time angle angle_forward')
Sample = collections.namedtuple('Sample', 'time latitude longitude roll pitch heading heave')


def datagrams(data):
  """Start, size, kind and time (s) of each datagram of a KMALL or format 261 file."""
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    seconds, nanoseconds = struct.unpack_from('<II', data, start + 12)
    yield start, size, kind, seconds + 1e-9 * nanoseconds
    start += size


def swaths(data):
  """The swaths of a file in time order."""
  return sorted(Swath(time, *struct.unpack_from('<f', data, start + HEADING), *struct.unpack_from('<f', data, start + DEPTH),
                      *struct.unpack_from('<dd', data, start + POSITION))
                for start, _, kind, time in datagrams(data) if kind == b'#MRZ')


def samples(data, sensor):
  """The motion samples of a sensor (0 or 1) in time order."""
  values = []
  for start, _, kind, _ in datagrams(data):
    if kind == b'#SKM' and data[start + 22] == sensor:
      info_size, _, _, _, number, size = struct.unpack_from('<HBBHHH', data, start + 20)
      for place in range(start + 20 + info_size, start + 20 + info_size + number * size, size):
        seconds, nanoseconds = struct.unpack_from('<II', data, place + 8)
        latitude, longitude = struct.unpack_from('<dd', data, place + 20)
        values.append(Sample(seconds + 1e-9 * nanoseconds, latitude, longitude, *struct.unpack_from('<4f', data, place + 40)))
  return sorted(values)


def pings(data):
  """The navigation, depth and attitude that mbpreprocess stored for each swath (#XMT), in time order."""
  values = []
  for start, _, kind, time in datagrams(data):
    if kind == b'#XMT':
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      values.append(Ping(time, *struct.unpack_from('<4d4f', data, info + 8)))
  return sorted(values)


def beams(data):
  """The travel times (s) and acrosstrack and alongtrack angles (degrees) that mbpreprocess stored (#XMT)."""
  values = []
  for start, _, kind, _ in datagrams(data):
    if kind == b'#XMT':
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      info_size, size = struct.unpack_from('<HH', data, info)
      number, = struct.unpack_from('<i', data, info + 56)
      values += [Beam(*struct.unpack_from('<4x3f', data, info + info_size + i * size)) for i in range(number)]
  return values


def interpolate(values, time):
  """The values (a list of tuples that start with the time) at a time."""
  after = next(i for i, value in enumerate(values) if value[0] > time)
  first, second = values[after - 1], values[after]
  part = (time - first[0]) / (second[0] - first[0])
  return type(first)(*(a + part * (b - a) for a, b in zip(first, second)))


def distance(position, other):
  """Horizontal distance (m) between two positions."""
  north = math.radians(position.latitude - other.latitude) * 6371000.0
  east = math.radians(position.longitude - other.longitude) * 6371000.0 * math.cos(math.radians(position.latitude))
  return math.hypot(north, east)


class KmallInputsTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    cls.programs = os.path.abspath('../../src/utilities')
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, 'EX2101_0351_cut.kmall.xz')) as f:
      cls.em304 = f.read()
    with lzma.open(os.path.join(testdata, 'FKt260517_0002_cut.kmall.xz')) as f:
      cls.em712 = f.read()

  def setUp(self):
    self.directory = tempfile.TemporaryDirectory()
    self.addCleanup(self.directory.cleanup)

  def write(self, name, content):
    with open(os.path.join(self.directory.name, name), 'wb' if isinstance(content, bytes) else 'w') as f:
      f.write(content)

  def read(self, name):
    with open(os.path.join(self.directory.name, name), 'rb') as f:
      return f.read()

  def run_program(self, *command):
    """Run a program in the directory of the test. Returns what it writes to stdout and to stderr."""
    env = dict(os.environ)
    env['PATH'] = self.programs + os.pathsep + env.get('PATH', '')
    result = subprocess.run([os.path.join(self.programs, command[0])] + list(command[1:]), cwd=self.directory.name, env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
    self.assertEqual(result.returncode, 0, result.stderr)
    return result.stdout, result.stderr

  def preprocess(self, kmall, *options):
    """Run mbpreprocess on a KMALL file. Returns the output file and the messages."""
    self.write('file.kmall', kmall)
    _, messages = self.run_program('mbpreprocess', '--input=file.kmall', '--format=261', *options)
    return self.read('file.mb261'), messages

  def testActiveEm(self):
    """Heading and attitude come from the ACTIVE_EM sensor with its angular offsets (heading 0.15 degrees, those of the
    other sensor are 0), the positions from the ACTIVE_VEL sensor, as that of the ACTIVE_EM sensor has none."""
    output, _ = self.preprocess(self.em304)
    pairs = list(zip(swaths(output), swaths(self.em304)))
    self.assertEqual(len(pairs), 4)
    for swath, logged in pairs[2:]:  # the motion data start after the first ping
      self.assertNotEqual(swath, logged)
      self.assertAlmostEqual(swath.heading, logged.heading, delta=0.03)
      self.assertLess(distance(swath, logged), 0.1)

  def testChosenMotionSensor(self):
    """A motion sensor chosen by the user has its own angular offsets: those of the first sensor of the EM 712 are 0.29,
    -0.15 and -0.10, of the second one, which the sonar uses, 0.28, -0.14 and -0.32 degrees (roll, pitch, heading)."""
    for sensor, options, offsets in ((0, ['--heading-async=29', '--attitude-async=29'], (0.29, -0.15, -0.10)),
                                     (1, ['--heading-async=30', '--attitude-async=30'], (0.28, -0.14, -0.32)),
                                     (1, [], (0.28, -0.14, -0.32))):
      with self.subTest(sensor=sensor, options=options):
        output, _ = self.preprocess(self.em712, *options)
        swath, = swaths(output)
        ping, = pings(output)
        sample = interpolate(samples(self.em712, sensor), swath.time)
        # the angles are combined as rotations, which differs a little from the sum of the angles
        self.assertAlmostEqual(ping.roll, sample.roll + offsets[0], delta=0.012)
        self.assertAlmostEqual(ping.pitch, sample.pitch + offsets[1], delta=0.012)
        self.assertAlmostEqual(swath.heading, sample.heading + offsets[2], delta=0.012)

  def testFlipSigns(self):
    """A sign that is wrong according to the platform file is changed once, before the angular offsets are applied (roll
    0.28 and pitch -0.14 degrees)."""
    self.write('file.kmall', self.em712)
    self.run_program('mbmakeplatform', '--swath=file.kmall', '--swath-format=261', '--output=file.plf')
    platform = self.read('file.plf').decode()
    sensor = re.search('^SOURCE_ROLLPITCH +([0-9]+)', platform, re.MULTILINE).group(1)
    sample = interpolate(samples(self.em712, 1), swaths(self.em712)[0].time)
    for keyword, signs in ((None, (1, 1)), ('SENSOR_FLIPSIGN_ROLL', (-1, 1)), ('SENSOR_FLIPSIGN_PITCH', (1, -1))):
      with self.subTest(keyword=keyword):
        self.write('flip.plf', platform + ('%s %s\n' % (keyword, sensor) if keyword else ''))
        output, _ = self.preprocess(self.em712, '--platform-file=flip.plf')
        ping, = pings(output)
        self.assertAlmostEqual(ping.roll, signs[0] * sample.roll + 0.28, delta=0.012)
        self.assertAlmostEqual(ping.pitch, signs[1] * sample.pitch - 0.14, delta=0.012)

  def testSensordepthFile(self):
    """A file with the true depth of the sonar at each moment changes nothing. The depth of the ship changes with the heave,
    which was added a second time between the transmission and the echo."""
    swath, = swaths(self.em712)
    motion = samples(self.em712, 1)
    draft = swath.depth - interpolate(motion, swath.time).heave
    self.write('depth.txt', ''.join('%.6f %.4f\n' % (sample.time, draft + sample.heave) for sample in motion))
    before, after = (beams(self.preprocess(self.em712, *options)[0])
                     for options in ([], ['--sensordepth-file=depth.txt', '--sensordepth-file-format=1']))
    self.assertEqual(len(before), len(after))
    for beam, other in zip(before, after):
      self.assertAlmostEqual(beam.time, other.time, delta=1e-6)
      self.assertAlmostEqual(beam.angle, other.angle, delta=0.001)

  def testSonarTrack(self):
    """The track of the sonar, given back as the navigation of the sonar (sensor 0), leaves the positions as they are. The
    sonar reference point is acrosstrack that of the receive array, 1.29 m from the transmit array."""
    output, _ = self.preprocess(self.em712)
    swath, = swaths(output)
    ping, = pings(output)
    self.assertGreater(distance(swath, ping), 2.0)
    self.write('track.txt', ''.join('%.6f %.10f %.10f 5.0\n' % (ping.time + seconds, ping.longitude, ping.latitude)
                                    for seconds in (-20, 20)))
    output, _ = self.preprocess(self.em712, '--nav-file=track.txt', '--nav-file-format=1', '--nav-sensor=0')
    self.assertLess(distance(swaths(output)[0], swath), 0.002)
    self.assertLess(distance(pings(output)[0], ping), 0.002)

  def testHeadingFilterNorth(self):
    """The filter of the heading gives the same result when the ship passes north as on another course. The two courses are
    the real one turned by constant angles."""
    motion = samples(self.em712, 1)
    course = interpolate(motion, swaths(self.em712)[0].time).heading
    results = []
    for angle in (90, 0):
      self.write('heading.txt', ''.join('%.6f %.6f\n' % (sample.time, (sample.heading - course + angle) % 360) for sample in motion))
      output, _ = self.preprocess(self.em712, '--heading-file=heading.txt', '--heading-file-format=1', '--filter=1',
                                  '--filter-apply-heading')
      results.append(swaths(output)[0].heading)
    self.assertAlmostEqual(math.remainder(results[1] - results[0] + 90, 360), 0, delta=0.001)


  def testSensordepthOfEachPing(self):
    """A file with one depth for each ping (as an fnv file has them) or each swath changes nothing if these are those of the
    sonar: between them, and after the last one, the depth changes with the heave, and from one swath of a ping to the next
    as the sonar logged it."""
    expected, _ = self.preprocess(self.em304)
    for name, step in (('ping', 2), ('swath', 1)):
      with self.subTest(name=name):
        self.write('depth.txt', ''.join('%.6f %.4f\n' % (swath.time, swath.depth) for swath in swaths(expected)[::step]))
        output, _ = self.preprocess(self.em304, '--sensordepth-file=depth.txt', '--sensordepth-file-format=1',
                                    '--sensordepth-sensor=0')
        self.assertEqual(len(swaths(output)), 4)
        for swath, other in zip(swaths(output), swaths(expected)):
          self.assertAlmostEqual(swath.depth, other.depth, delta=0.0002)
        self.assertEqual(len(beams(output)), len(beams(expected)))
        for beam, other in zip(beams(output), beams(expected)):
          self.assertAlmostEqual(beam.time, other.time, delta=1e-5)
          self.assertAlmostEqual(beam.angle, other.angle, delta=0.001)

if __name__ == '__main__':
  unittest.main()
