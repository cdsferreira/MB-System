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
import datetime
import lzma
import math
import os
import re
import struct
import subprocess
import tempfile
import unittest

# places in a #MRZ datagram of the heading, the depth of the transducer and, after it, the height of the water level relative
# to the reference point (floats, positive down), and of latitude and longitude (doubles)
HEADING, DEPTH, POSITION = 132, 140, 160

Swath = collections.namedtuple('Swath', 'time heading depth water_level latitude longitude')
Fix = collections.namedtuple('Fix', 'time latitude longitude')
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
  return sorted(Swath(time, *struct.unpack_from('<f', data, start + HEADING), *struct.unpack_from('<2f', data, start + DEPTH),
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


def fixes(data, system):
  """The positions of a receiver (0 or 1) as the sonar read them from its sentences (#SPO), and the lines of these sentences
  (GGA) and those of the clock (ZDA), all in time order."""
  positions = []
  lines = []
  for start, size, kind, time in datagrams(data):
    sentence = re.search(rb'[$]..(GGA|ZDA),[ -~]*', data[start:start + size])
    if kind == b'#SCL' or (kind == b'#SPO' and data[start + 22] == system):
      lines.append((time, sentence.group().decode()))
      if kind == b'#SPO':
        seconds, nanoseconds, _, latitude, longitude = struct.unpack_from('<IIfdd', data, start + 28)
        positions.append(Fix(seconds + 1e-9 * nanoseconds, latitude, longitude))
  return sorted(positions), [line for _, line in sorted(lines)]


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


def vehicle(data):
  """The data of a ship as those of an underwater vehicle that dives with 1 m/s: with an active depth sensor (DPHI) at the
  reference point and its depth (#SDE) at each swath and every 0.1 s between them. As in such data the logged depth of the
  transducer (here 0.3 m less) is not the one that belongs to the soundings, which are relative to the water level."""
  start = swaths(data)[0].time
  parts = []
  for place, size, kind, time in datagrams(data):
    part = bytearray(data[place:place + size])
    if kind == b'#MRZ':
      depth, water_level = struct.unpack_from('<2f', part, DEPTH)
      struct.pack_into('<2f', part, DEPTH, depth + (time - start) - 0.3, water_level - (time - start))
    elif kind == b'#IIP':
      text = part[22:-4].replace(b'DPHI:U=NOT_SET', b'DPHI:X=0.000;Y=0.000;Z=0.000;D=0.000;U=ACTIVE')
      size = 22 + len(text) + 4
      part = struct.pack('<I', size) + part[4:20] + struct.pack('<H', len(text) + 2) + text + struct.pack('<I', size)
    parts.append((time, bytes(part)))
  values = [(swath.time, start - swath.time + swath.water_level) for swath in swaths(data)]
  times = [time for time, _ in values] + [start + 0.1 * i + 0.05 for i in range(int(10 * (values[-1][0] - start)))]
  header = next(data[place + 8:place + 12] for place, _, kind, _ in datagrams(data) if kind == b'#MRZ')
  for time in times:
    before, after = next(pair for pair in zip(values, values[1:]) if pair[0][0] <= time <= pair[1][0])
    depth = -before[1] - (time - before[0]) / (after[0] - before[0]) * (after[1] - before[1])
    body = struct.pack('<4H4f2d', 8, 0, 1, 0, depth, depth, 0.0, 1.0, 200.0, 200.0) + b'depth   '
    size = 20 + len(body) + 4
    parts.append((time, struct.pack('<I4s', size, b'#SDE') + header + struct.pack('<2I', int(time), round(time % 1 * 1e9))
                  + body + struct.pack('<I', size)))
  return b''.join(part for _, part in sorted(parts, key=lambda pair: pair[0]))


def array_height(sample, roll, pitch):
  """Height (m, positive down) of the transmit array of the EM 712 relative to the reference point (TRAI_TX1 line of the
  installation text) for the roll and pitch of a motion sample and the angular offsets of the sensor (degrees)."""
  roll, pitch = math.radians(sample.roll + roll), math.radians(sample.pitch + pitch)
  return 2.841 * math.sin(pitch) + (-0.143 * math.sin(roll) + 7.835 * math.cos(roll)) * math.cos(pitch)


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

  def soundings(self, name='file.mb261'):
    """The depth of the sonar and that of each sounding in an output file of mbpreprocess."""
    listing, _ = self.run_program('mblist', '--input=' + name, '--format=261', '--output-format=cz', '--beam-range=A')
    return [[float(value) for value in line.split()] for line in listing.splitlines()]

  def process(self, name, *parameters):
    """Run mbprocess on an output file of mbpreprocess with parameters for mbset. Returns the navigation, attitude and soundings
    that it writes."""
    output = name.replace('.mb261', 'p.mb261')
    if os.path.exists(os.path.join(self.directory.name, output)):  # mbprocess may stop without a new one
      os.remove(os.path.join(self.directory.name, output))
    self.run_program('mbset', '--input=' + name, *parameters)
    self.run_program('mbprocess', '--force', '--input=' + name)
    os.remove(os.path.join(self.directory.name, name + '.par'))
    return self.run_program('mblist', '--input=' + output, '--format=261', '--output-format=tMXYHcRPrz', '--beam-range=A')[0]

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

  def testRawFile(self):
    """Roll, pitch and heave of a raw file, which has no #XMT yet, are those of the motion sensor that the sonar uses."""
    self.write('file.kmall', self.em712)
    output, _ = self.run_program('mblist', '--input=file.kmall', '--format=261', '--output-format=MRPr')
    time, roll, pitch, heave = [float(value) for value in output.split()]
    used, other = [interpolate(samples(self.em712, sensor), time) for sensor in (1, 0)]
    self.assertGreater(abs(used.heave - other.heave), 0.02)
    self.assertAlmostEqual(roll, used.roll, delta=0.002)
    self.assertAlmostEqual(pitch, used.pitch, delta=0.002)
    self.assertAlmostEqual(heave, used.heave, delta=0.002)

  def testRawFileHeaveMarkedInvalid(self):
    """The logged heave of a raw file is used also if its samples are marked as invalid (status bit 0x08), as the sonar does."""
    marked = bytearray(self.em712)
    for start, _, kind, _ in datagrams(self.em712):
      if kind == b'#SKM':
        info_size, _, _, _, number, size = struct.unpack_from('<HBBHHH', marked, start + 20)
        for i in range(number):
          marked[start + 20 + info_size + i * size + 16] |= 0x08
    listings = []
    for data in (self.em712, bytes(marked)):
      self.write('file.kmall', data)
      listings.append(self.run_program('mblist', '--input=file.kmall', '--format=261', '--output-format=MRPr')[0])
    self.assertNotEqual(float(listings[0].split()[3]), 0.0)
    self.assertEqual(listings[0], listings[1])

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
    """A file with the true depth of the sonar at each moment changes nothing, whether the sonar (sensor 0) is named as the
    sensor that measured it or not. The depth changes with heave, roll and pitch, also between the transmission and the
    echo."""
    swath, = swaths(self.em712)
    motion = samples(self.em712, 1)
    height = lambda sample: array_height(sample, 0.28, -0.14) + sample.heave
    level = height(interpolate(motion, swath.time)) - swath.depth
    self.write('depth.txt', ''.join('%.6f %.5f\n' % (sample.time, height(sample) - level) for sample in motion))
    expected, _ = self.preprocess(self.em712)
    for options in ([], ['--sensordepth-sensor=0']):
      with self.subTest(options=options):
        output, _ = self.preprocess(self.em712, '--sensordepth-file=depth.txt', '--sensordepth-file-format=1', *options)
        self.assertAlmostEqual(swaths(output)[0].depth, swath.depth, delta=0.001)
        self.assertEqual(len(beams(output)), len(beams(expected)))
        for beam, other in zip(beams(output), beams(expected)):
          self.assertAlmostEqual(beam.time, other.time, delta=2e-6)
          self.assertAlmostEqual(beam.angle, other.angle, delta=0.0002)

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

  def testRecordsWithoutDepth(self):
    """Only the records of a depth sensor (type 59) have a measured depth. With another type in the options the depth of the
    sonar was that of the ping before, without a message. A ship keeps the logged depth, also if there are records of an
    underwater vehicle in the same run."""
    ship, _ = self.preprocess(self.em304)
    under_water, _ = self.preprocess(vehicle(self.em304))
    for data, expected, kind in ((self.em304, ship, 29), (vehicle(self.em304), under_water, 1)):
      with self.subTest(kind=kind):
        output, messages = self.preprocess(data, '--sensordepth-async=%d' % kind)
        self.assertIn('--sensordepth-async=%d is not used for file.kmall' % kind, messages)
        for swath, other in zip(swaths(output), swaths(expected)):
          self.assertAlmostEqual(swath.depth, other.depth, delta=0.0001)
    self.write('vehicle.kmall', vehicle(self.em304))
    self.write('list.mb-1', 'vehicle.kmall 261\nfile.kmall 261\n')
    self.preprocess(self.em304)
    self.run_program('mbpreprocess', '--input=list.mb-1', '--format=-1', '--sensordepth-async=59')
    output = self.read('file.mb261')
    self.assertEqual([swath.depth for swath in swaths(output)], [swath.depth for swath in swaths(ship)])

  def testSoundingsMoveWithSonar(self):
    """If a file puts the sonar one metre deeper, the soundings are one metre deeper too, before any recalculation, unless
    the user does not want the survey data to change."""
    output, _ = self.preprocess(self.em304)
    before = self.soundings()
    self.write('depth.txt', ''.join('%.6f %.4f\n' % (swath.time, swath.depth + 1.0) for swath in swaths(output)[::2]))
    for options, change in (([], 1.0), (['--no-change-survey'], 0.0)):
      with self.subTest(options=options):
        self.preprocess(self.em304, '--sensordepth-file=depth.txt', '--sensordepth-file-format=1', '--sensordepth-sensor=0',
                        *options)
        after = self.soundings()
        self.assertGreater(len(after), 1000)
        self.assertEqual(len(before), len(after))
        for old, new in zip(before, after):
          self.assertAlmostEqual(new[0] - old[0], 1.0, delta=0.002)
          self.assertAlmostEqual(new[1] - old[1], change, delta=0.002)

  def testSoundingsMoveWithVehicle(self):
    """Whatever changes the depth of the sonar of an underwater vehicle (its depth sensor, roll and pitch, the place of the
    sonar on the vehicle, or the times), the soundings, which are relative to the water level, move with the sonar. If
    the user chooses the depth sensor of the vehicle, whose depth is used anyway, or gives its own platform file, nothing
    changes."""
    data = vehicle(self.em304)
    self.write('file.kmall', data)
    self.run_program('mbmakeplatform', '--swath=file.kmall', '--swath-format=261', '--output=own.plf')
    self.write('lower.plf', re.sub('(?m)^(OFFSET_POSITION +0 +0 +[^ ]+ +[^ ]+ +)([^ ]+)',
                                   lambda match: '%s%f' % (match.group(1), float(match.group(2)) - 0.5),
                                   self.read('own.plf').decode()))
    self.write('pitch.txt', ''.join('%.9f %.9f %.9f %.9f\n' % (sample.time, sample.roll, sample.pitch + 2.0, sample.heave)
                                    for sample in samples(self.em304, 1)))
    expected = swaths(self.preprocess(data)[0])
    self.assertEqual(len(expected), 4)
    self.assertAlmostEqual(expected[0].depth, swaths(self.em304)[0].depth, delta=0.1)  # not that logged with -0.3 m
    before = self.soundings()
    latency = ['--time-latency-constant=0.5']
    for options, change in ((['--sensordepth-async=59'], 0.0), (['--sensordepth-async=59', '--no-change-survey'], 0.0),
                            (['--platform-file=own.plf'], 0.0), (['--platform-file=lower.plf'], 0.5),
                            (['--filter=3', '--filter-apply-sensordepth'], None), (['--filter=3'], None),
                            (['--filter=3', '--filter-apply-attitude'], None),
                            (['--attitude-file=pitch.txt', '--attitude-file-format=1'], None),
                            (['--time-latency-constant=2', '--time-latency-apply-attitude'], None),
                            (latency + ['--time-latency-apply-sensordepth'], 0.5),
                            (latency + ['--time-latency-apply-sensordepth', '--time-latency-apply-attitude'], 0.5),
                            (latency + ['--time-latency-apply-survey'], -0.5)):
      with self.subTest(options=options):
        output, _ = self.preprocess(data, *options)
        after = self.soundings()
        self.assertGreater(len(after), 1000)
        self.assertEqual(len(before), len(after))
        if change == 0.0:
          for old, new in zip(before, after):
            self.assertAlmostEqual(new[1], old[1], delta=0.002)
        elif change is None:
          self.assertTrue(any(abs(new[1] - old[1]) > 0.005 for old, new in zip(before, after)))
        else:  # not in the first and last ping, for which the first and last depth are used
          self.assertTrue(any(abs(new[1] - old[1] - change) < 0.05 for old, new in zip(before, after)))
        # The two swaths of the first ping are before the first motion sample: which roll and pitch the sonar used for the
        # height of its array on the vehicle is not known there
        changed = options[0] in ('--filter=3', '--attitude-file=pitch.txt') or '--time-latency-apply-attitude' in options
        for old, new in list(zip(expected, swaths(output)))[2 if changed else 0:]:
          self.assertAlmostEqual(new.depth + new.water_level, old.depth + old.water_level, delta=0.0005)

  def testDepthOfFirstPing(self):
    """The first ping of a vehicle file is often older than the first sample of its depth sensor, here by 1 s. The depth of
    this ping comes then from the height of the water level that the sonar stored with it, not from the first sample."""
    data = vehicle(self.em304)
    expected = swaths(self.preprocess(data)[0])
    start, end = expected[0].time, expected[-1].time
    data = b''.join(data[place:place + size] for place, size, kind, time in datagrams(data)
                    if kind != b'#SDE' or start + 1.0 < time < end - 1.0)
    self.write('file.kmall', data)
    self.run_program('mbmakeplatform', '--swath=file.kmall', '--swath-format=261', '--output=own.plf')
    self.write('lower.plf', re.sub('(?m)^(OFFSET_POSITION +0 +0 +[^ ]+ +[^ ]+ +)([^ ]+)',
                                   lambda match: '%s%f' % (match.group(1), float(match.group(2)) - 0.5),
                                   self.read('own.plf').decode()))
    for options, change in (([], 0.0), (['--platform-file=own.plf'], 0.0), (['--platform-file=lower.plf'], 0.5)):
      with self.subTest(options=options):
        output = swaths(self.preprocess(data, *options)[0])
        self.assertEqual(len(output), len(expected))
        for swath, other in zip(output, expected):
          self.assertAlmostEqual(swath.depth, other.depth + change, delta=0.01)
          self.assertAlmostEqual(swath.depth + swath.water_level, other.depth + other.water_level, delta=0.01)

  def testAttitudeFile(self):
    """The values of an attitude file have the signs of the KMALL data (roll positive with the port side up, heave down): the
    samples of the sensor that the sonar uses, given back as a file, change nothing, and the depth of the sonar by less than
    0.001 m (the sonar adds the angular offsets, here they are combined as rotations)."""
    self.write('attitude.txt', ''.join('%.9f %.9f %.9f %.9f\n' % (sample.time, sample.roll, sample.pitch, sample.heave)
                                       for sample in samples(self.em712, 1)))
    expected, _ = self.preprocess(self.em712)
    output, _ = self.preprocess(self.em712, '--attitude-file=attitude.txt', '--attitude-file-format=1')
    self.assertEqual(len(beams(output)), len(beams(expected)))
    for name in Ping._fields:
      self.assertAlmostEqual(getattr(pings(output)[0], name), getattr(pings(expected)[0], name),
                             delta=1e-3 if name == 'depth' else 1e-5)
    self.assertLess(max(abs(a - b) for new, old in zip(beams(output), beams(expected)) for a, b in zip(new, old)), 1e-4)

  def testHeave(self):
    """The heave of another motion sensor, or that of a file, replaces the one that is part of the logged depth of the sonar,
    and so do roll and pitch, which change the height of the transmit array. The soundings move with the sonar. A file
    without heave (zero throughout) changes only roll and pitch. Nothing changes if the user does not want the survey data to
    change, with a file that does not cover the ping, or with one whose samples are too far apart (0.5 s)."""
    motion = samples(self.em712, 1)
    time, depth = swaths(self.em712)[0].time, swaths(self.em712)[0].depth
    used, other = [interpolate(samples(self.em712, sensor), time) for sensor in (1, 0)]
    height = array_height(used, 0.28, -0.14)
    for name, heave, pitch, end, step in (('own', 0.0, 0.0, math.inf, 1), ('higher', 1.0, 0.0, math.inf, 1),
                                          ('pitched', 0.0, 5.0, math.inf, 1), ('none', None, 0.0, math.inf, 1),
                                          ('pitched_only', None, 5.0, math.inf, 1),
                                          ('early', 1.0, 0.0, time - 1.0, 1), ('coarse', 1.0, 0.0, math.inf, 50)):
      self.write(name, ''.join('%.9f %.9f %.9f %.9f\n' % (sample.time, sample.roll, sample.pitch + pitch,
                                                          0.0 if heave is None else sample.heave + heave)
                               for sample in motion[::step] if sample.time < end))
    self.preprocess(self.em712)
    before = self.soundings()
    higher = array_height(other, 0.29, -0.15) - height
    pitched = array_height(used, 0.28, -0.14 + 5.0) - height
    self.assertGreater(pitched, 0.2)
    for options, change in ((['--attitude-async=29'], other.heave - used.heave + higher),
                            (['--attitude-async=29', '--no-change-survey'], 0.0), (['--attitude-zero-heave'], -used.heave),
                            (['--attitude-file=own', '--attitude-file-format=1'], 0.0),
                            (['--attitude-file=higher', '--attitude-file-format=1'], 1.0),
                            (['--attitude-file=pitched', '--attitude-file-format=1'], pitched),
                            (['--attitude-file=none', '--attitude-file-format=1'], 0.0),
                            (['--attitude-file=pitched_only', '--attitude-file-format=1'], pitched),
                            (['--attitude-file=early', '--attitude-file-format=1'], 0.0),
                            (['--attitude-file=coarse', '--attitude-file-format=1'], 0.0)):
      with self.subTest(options=options):
        output, _ = self.preprocess(self.em712, *options)
        self.assertAlmostEqual(swaths(output)[0].depth - depth, change, delta=0.001)
        after = self.soundings()
        self.assertGreater(len(after), 100)
        self.assertEqual(len(before), len(after))
        for old, new in zip(before, after):
          self.assertAlmostEqual(new[1] - old[1], change, delta=0.002)

  def testZeroHeave(self):
    """Without heave the depth of the sonar loses the heave that the sonar used in all pings, also in the first one, which has
    no motion samples. This heave is the height of the water level at rest (SWLZ=1.800 in the installation text) minus that
    in the #MRZ."""
    output, _ = self.preprocess(self.em304, '--attitude-zero-heave')
    self.assertGreater(samples(self.em304, 0)[0].time, swaths(self.em304)[1].time)
    self.assertEqual(len(swaths(output)), 4)
    for swath, logged in zip(swaths(output), swaths(self.em304)):
      self.assertAlmostEqual(swath.depth, logged.depth - (1.8 - logged.water_level), delta=0.001)
      self.assertAlmostEqual(swath.water_level, 1.8, delta=0.001)

  def testDelayedHeave(self):
    """The delayed heave of a motion sensor replaces the real-time heave in the depth of the sonar and in the soundings. It
    comes with its own times 132 s later, so that of the last pings of a file is in the next file. Here this is the same
    file with later times, and with a delayed heave that is 0.3 m greater than the heave and repeated in four samples, as
    some sensors give it. Four samples have an impossible one, as in damaged data. Without the next file, or without a
    delayed heave in the data, nothing changes."""
    ping, = swaths(self.em712)
    later = bytearray(self.em712)
    for start, _, kind, _ in datagrams(self.em712):
      seconds, = struct.unpack_from('<I', later, start + 12)
      struct.pack_into('<I', later, start + 12, seconds + 132)
      if kind == b'#SKM':
        info_size, _, _, _, number, size = struct.unpack_from('<HBBHHH', later, start + 20)
        places = [start + 20 + info_size + i * size for i in range(number)]
        for i, place in enumerate(places):
          seconds, nanoseconds = struct.unpack_from('<II', self.em712, places[i - i % 4] + 8)
          heave, = struct.unpack_from('<f', self.em712, places[i - i % 4] + 52)
          if abs(seconds + 1e-9 * nanoseconds - ping.time) < 0.02:
            heave = (math.nan, math.inf, 1e30, -500.0)[i // 4 % 4]
          struct.pack_into('<IIf', later, place + size - 12, seconds, nanoseconds, heave + 0.3)
          struct.pack_into('<I', later, place + 8, struct.unpack_from('<I', later, place + 8)[0] + 132)
    self.write('later.kmall', bytes(later))
    self.write('list.mb-1', 'file.kmall 261\nlater.kmall 261\n')
    output, _ = self.preprocess(self.em712)
    depth = swaths(output)[0].depth
    before = self.soundings()
    for name, change, missing in ('file.kmall', 0.0, 'file.kmall'), ('list.mb-1', 0.3, 'later.kmall'):
      with self.subTest(name=name):
        _, messages = self.run_program('mbpreprocess', '--input=' + name, '--attitude-delayed-heave')
        self.assertEqual(re.findall('Warning: (.*?) keep the real-time heave', messages), ['1 of 1 survey records of ' + missing])
        self.assertAlmostEqual(swaths(self.read('file.mb261'))[0].depth - depth, change, delta=0.001)
        after = self.soundings()
        self.assertGreater(len(after), 100)
        self.assertEqual(len(before), len(after))
        for old, new in zip(before, after):
          self.assertAlmostEqual(new[1] - old[1], change, delta=0.002)

    # the output of the first file is made again, that of the second one, which has its delayed heave, is up to date
    expected = self.read('file.mb261')
    os.remove(os.path.join(self.directory.name, 'file.mb261'))
    for name in ('file.kmall', 'later.kmall'):
      os.utime(os.path.join(self.directory.name, name), (1.0e9, 1.0e9))
    self.run_program('mbpreprocess', '--input=list.mb-1', '--attitude-delayed-heave', '--skip-existing')
    self.assertEqual(swaths(self.read('file.mb261')), swaths(expected))

    # data without a delayed heave, alone and together with a file that has one, and with an attitude file
    expected, _ = self.preprocess(self.em304)
    output, messages = self.preprocess(self.em304, '--attitude-delayed-heave')
    self.assertIn('no delayed heave was found', messages)
    self.assertEqual(output, expected)
    self.write('list.mb-1', 'file.kmall 261\nlater.kmall 261\n')
    _, messages = self.run_program('mbpreprocess', '--input=list.mb-1', '--attitude-delayed-heave')
    self.assertIn('2 of 2 survey records of file.kmall keep the real-time heave', messages)
    self.assertEqual(self.read('file.mb261'), expected)
    self.write('attitude.txt', ''.join('%.6f %.3f %.3f %.3f\n' % (sample.time, sample.roll, sample.pitch, sample.heave)
                                       for sample in samples(self.em712, 1)))
    _, messages = self.preprocess(self.em712, '--attitude-file=attitude.txt', '--attitude-file-format=1',
                                  '--attitude-delayed-heave')
    self.assertIn('the heave is taken from the attitude file', messages)

    # a ping in front of the first motion sample keeps the real-time heave, too, and is counted in the warning
    self.write('file.kmall', b''.join(self.em712[start:start + size] for start, size, kind, time in datagrams(self.em712)
                                      if kind != b'#SKM' or time > ping.time))
    depths = []
    for options in (), ('--attitude-delayed-heave',):
      _, messages = self.run_program('mbpreprocess', '--input=list.mb-1', *options)
      depths.append(swaths(self.read('file.mb261'))[0].depth)
    self.assertEqual(depths[0], depths[1])
    self.assertEqual(re.findall('Warning: (.*?) keep the real-time heave', messages),
                     ['1 of 1 survey records of ' + name for name in ('file.kmall', 'later.kmall')])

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

  def testFilterAtFileEnd(self):
    """The mean of the positions on one side of a ping at the start or the end of a file is that of another place, more
    than 1 m away here. The filter must not move a ship that keeps its course and speed."""
    for name, data in (('em304', self.em304), ('em712', self.em712)):
      with self.subTest(name=name):
        before, _ = self.preprocess(data)
        after, _ = self.preprocess(data, '--filter=3', '--filter-apply-nav')
        distances = [distance(swath, other) for swath, other in zip(swaths(after), swaths(before))]
        self.assertGreater(max(distances), 0.0)
        self.assertLess(max(distances), 0.3)

  def testFilterWithGap(self):
    """The filter gives the same values if another file, here from another year, is preprocessed in the same run."""
    unfiltered, _ = self.preprocess(self.em712)
    expected, _ = self.preprocess(self.em712, '--filter=1')
    change = max(abs(a - b) for a, b in zip(pings(expected)[0][6:], pings(unfiltered)[0][6:]))
    self.assertGreater(change, 0.05)
    self.write('other.kmall', self.em304)
    self.write('list.mb-1', 'file.kmall 261\nother.kmall 261\n')
    self.run_program('mbpreprocess', '--input=list.mb-1', '--format=-1', '--filter=1')
    output = self.read('file.mb261')
    for a, b in zip(pings(output)[0], pings(expected)[0]):
      self.assertAlmostEqual(a, b, delta=1e-6)

  def testNmeaNavigation(self):
    """The positions from a file with the sentences of a receiver (GGA) are those that the sonar read from the same
    sentences, also with only one sentence of the clock (ZDA), which has the date. The speed is that between them."""
    positions, lines = fixes(self.em304, 0)
    self.assertEqual(len(positions), 5)
    speed = distance(positions[0], positions[-1]) / (positions[-1].time - positions[0].time)
    clock = [line for line in lines if 'ZDA' in line]
    receiver = [line for line in lines if 'GGA' in line]
    for name, sentences in (('all sentences', lines), ('one date', clock[:1] + receiver)):
      with self.subTest(name=name):
        self.write('nav.nmea', '\n'.join(sentences) + '\n')
        output, _ = self.preprocess(self.em304, '--nav-file=nav.nmea', '--nav-file-format=7')
        # the first ping is before the first position
        for swath, ping in list(zip(swaths(output), pings(output)))[2:]:
          self.assertLess(distance(swath, interpolate(positions, swath.time)), 0.02)
          self.assertAlmostEqual(ping.speed, speed, delta=0.05)

        # mbprocess takes them as the positions of the sonar
        self.preprocess(self.em304)
        self.run_program('mbset', '--input=file.mb261', '-PNAVFILE:nav.nmea', '-PNAVFORMAT:7')
        self.run_program('mbprocess', '--force', '--input=file.mb261')
        listing, _ = self.run_program('mblist', '--input=filep.mb261', '--format=261', '--output-format=MYX')
        position = Fix(*(float(value) for value in listing.splitlines()[1].split()))
        self.assertLess(distance(position, interpolate(positions, position.time)), 0.02)

  def testDamagedNmeaLines(self):
    """A damaged sentence is skipped, and the others are used as before, even if it seems to be of another day."""
    _, lines = fixes(self.em304, 0)
    clock, receiver = lines[1:3]
    self.assertTrue('ZDA' in clock and 'GGA' in receiver)
    fields = receiver.split(',')
    for name, index, line in (('wrong digit in the time', 2, receiver.replace(',00', ',20', 1)),
                              ('end lost within the longitude', 2, ','.join(fields[:4]) + ',' + fields[4][:4]),
                              ('two sentences joined', 2, receiver[:10] + receiver),
                              ('wrong day', 1, clock.replace(',02,', ',22,', 1))):
      with self.subTest(name=name):
        self.assertNotEqual(line, lines[index])
        outputs = []
        for damaged in ([], [line]):
          self.write('nav.nmea', '\n'.join(lines[:index] + damaged + lines[index + 1:]) + '\n')
          outputs.append(self.preprocess(self.em304, '--nav-file=nav.nmea', '--nav-file-format=7')[0])
        self.assertTrue(outputs[0] == outputs[1], 'the survey file is different')

  def testWrongNmeaTime(self):
    """Positions with a wrong time in a file without checksums are left out: one that is 10 hours late, two in a row, or one
    that is only 2.5 s late, wherever they are."""
    clock, receiver = [[line.split('*')[0] for line in fixes(self.em304, 0)[1] if name in line] for name in ('ZDA', 'GGA')]
    self.assertEqual(len(receiver), 5)
    self.write('own.mb261', self.preprocess(self.em304)[0])
    for wrong, late in ((0,), 100000), ((1,), 100000), ((2,), 100000), ((3,), 100000), ((0, 1), 100000), ((2,), 2.5):
      with self.subTest(wrong=wrong, late=late):
        lines = [clock[0]] + receiver
        without = [line for i, line in enumerate(lines) if i - 1 not in wrong]
        for i in wrong:
          fields = receiver[i].split(',')
          lines[i + 1] = ','.join([fields[0], '%010.3f' % (float(fields[1]) + late)] + fields[2:])
        outputs = []
        for content in (without, lines):
          self.write('nav.nmea', '\n'.join(content) + '\n')
          outputs.append(self.preprocess(self.em304, '--nav-file=nav.nmea', '--nav-file-format=7')[0])
          outputs.append(self.process('own.mb261', '-PNAVFILE:nav.nmea', '-PNAVFORMAT:7'))
        self.assertTrue(outputs[0] == outputs[2], 'the survey file of mbpreprocess is different')
        self.assertTrue(outputs[1] == outputs[3], 'the survey file of mbprocess is different')

  def testMissingValues(self):
    """A line with nan in place of a value is skipped, in the files for mbpreprocess and in those for mbprocess."""
    motion = samples(self.em712, 1)
    middle = next(i for i, sample in enumerate(motion) if sample.time > swaths(self.em712)[0].time)
    self.write('own.mb261', self.preprocess(self.em712)[0])
    for option, parameter, names in (('nav', 'NAV', ('longitude', 'latitude')), ('sensordepth', 'SONARDEPTH', ('heave',)),
                                     ('heading', None, ('heading',)), ('attitude', 'ATTITUDE', ('roll', 'pitch', 'heave')),
                                     (None, 'TIDE', ('heave',))):
      with self.subTest(option=option, parameter=parameter):
        lines = [' '.join(['%.9f' % sample.time] + ['%.9f' % getattr(sample, name) for name in names]) + '\n'
                 for sample in motion]
        without = lines[:middle] + lines[middle + 1:]
        missing = lines[:middle] + [lines[middle].rsplit(' ', 1)[0] + ' nan\n'] + lines[middle + 1:]
        outputs = []
        for content in (without, missing):
          self.write('values.txt', ''.join(content))
          if option:
            outputs.append(self.preprocess(self.em712, '--%s-file=values.txt' % option, '--%s-file-format=1' % option)[0])
          if parameter:
            outputs.append(self.process('own.mb261', '-P%sFILE:values.txt' % parameter, '-P%sFORMAT:1' % parameter))
        half = len(outputs) // 2
        self.assertTrue(outputs[:half] == outputs[half:], 'the survey file is different')

    self.write('own.mb261', self.preprocess(self.em304)[0])
    navigation = pings(self.read('own.mb261'))
    row = '2021 05 02 00 00 00.000000 %.6f %s %s 0.0 0.0 0.0 0.0 0.0 0.0\n'
    rows = [row % (ping.time, '%.10f' % ping.longitude, '%.10f' % ping.latitude) for ping in navigation]
    outputs = []
    for middle in ([], [row % (navigation[2].time, 'nan', 'nan')]):
      self.write('file.na0', ''.join(rows[:2] + middle + rows[3:]))
      outputs.append(self.process('own.mb261', '-PNAVADJFILE:file.na0', '-PNAVADJMODE:1'))
    self.assertTrue(outputs[0] == outputs[1], 'the survey file is different with adjusted navigation')

  def testShortLines(self):
    """A line of an fnv file that ends before the heading, the depth or the attitude is skipped."""
    self.preprocess(self.em304)
    first, second = [line.split() for line in self.read('file.mb261.fnv').decode().splitlines() if line[0] != '#']
    self.assertGreater(len(second), 14)
    for option, columns in (('heading', 9), ('sensordepth', 11), ('attitude', 14)):
      with self.subTest(option=option):
        outputs = []
        for content in ([first], [first, second[:columns]]):
          self.write('values.fnv', ''.join(' '.join(line) + '\n' for line in content))
          outputs.append(self.preprocess(self.em304, '--%s-file=values.fnv' % option, '--%s-file-format=9' % option)[0])
        self.assertTrue(outputs[0] == outputs[1], 'the survey file is different')

  def testFileFormats(self):
    """The same roll and depth of the sonar give the same soundings in each format of the files for mbprocess. The program
    could not read the formats 3 (day of the year) and 9 (the fnv files of MB-System)."""
    self.write('own.mb261', self.preprocess(self.em304)[0])
    own = self.soundings('own.mb261')
    rows = [(ping.time, ping.depth + 1.0, ping.roll + 0.5, ping.pitch, ping.heave) for ping in pings(self.read('own.mb261'))]
    formats = {1: '{0:.6f}', 2: '{1:%Y %m %d %H %M %S.%f}', 3: '{1:%Y %j %H %M %S.%f}', 4: '{1:%Y %j} {2} {1:%S.%f}',
               9: '{1:%Y %m %d %H %M %S.%f} {0:.6f} -65.0 18.0 90.0 9.0'}
    for name, columns in (('ATTITUDE', (2, 3, 4)), ('SONARDEPTH', (1, ))):
      outputs = {}
      for number, form in formats.items():
        lines = []
        for row in rows:
          moment = datetime.datetime(1970, 1, 1) + datetime.timedelta(microseconds=round(row[0] * 1e6))
          values = row[1:] if number == 9 else [row[column] for column in columns]
          lines.append(' '.join([form.format(row[0], moment, 60 * moment.hour + moment.minute)] + ['%.4f' % v for v in values]))
        self.write('values.txt', '\n'.join(lines) + '\n')
        listing = self.process('own.mb261', '-P%sFILE:values.txt' % name, '-P%sFORMAT:%d' % (name, number))
        outputs[number] = [[float(value) for value in line.split()] for line in listing.splitlines()]
      self.assertGreater(max(abs(new[-1] - old[1]) for new, old in zip(outputs[1], own)), 0.5)
      for number, output in outputs.items():
        with self.subTest(name=name, number=number):
          self.assertEqual(len(output), len(outputs[1]))
          self.assertLess(max(abs(a - b) for new, old in zip(output, outputs[1]) for a, b in zip(new[-5:], old[-5:])), 0.002)

  def testFilesWithoutValues(self):
    """If mbprocess finds no values in a file it stops, and the exit code says so."""
    self.write('own.mb261', self.preprocess(self.em304)[0])
    self.write('values.txt', 'text\n' * 5)
    for name in ('NAV', 'NAVADJ', 'ATTITUDE', 'SONARDEPTH', 'TIDE'):
      with self.subTest(name=name):
        # there is only one format of adjusted navigation
        options = ['-P%sFILE:values.txt' % name] + ([] if name == 'NAVADJ' else ['-P%sFORMAT:1' % name])
        self.run_program('mbset', '--input=own.mb261', *options)
        with self.assertRaisesRegex(AssertionError, 'read from file'):
          self.run_program('mbprocess', '--force', '--input=own.mb261')
        os.remove(os.path.join(self.directory.name, 'own.mb261.par'))

  def testKmallNavigation(self):
    """A KMALL file as navigation file gives the positions, heading and attitude of the motion sensors that the sonar uses,
    with the angular offsets, so that nothing changes if it is the file of the line itself."""
    for name, kmall in (('one sensor', self.em712), ('a second sensor for the positions', self.em304)):
      with self.subTest(name=name):
        expected, _ = self.preprocess(kmall)
        # the first ping of the EM 304 is before the first position
        position = swaths(self.preprocess(kmall, '--nav-file=file.kmall', '--nav-file-format=13')[0])[-1]
        self.assertLess(distance(position, swaths(expected)[-1]), 0.001)

        self.preprocess(kmall)
        self.run_program('mbset', '--input=file.mb261', '-PNAVFILE:file.kmall', '-PNAVFORMAT:13')
        self.run_program('mbprocess', '--force', '--input=file.mb261')
        values = []
        for file in ('file.mb261', 'filep.mb261'):
          listing, _ = self.run_program('mblist', '--input=' + file, '--format=261', '--output-format=HRP')
          values.append([float(value) for value in listing.splitlines()[-1].split()])
        for value, expected_value in zip(*values):
          self.assertAlmostEqual(value, expected_value, delta=0.011)

  def testKmallNavigationWithoutInstallation(self):
    """The values of two motion sensors are not mixed if a KMALL navigation file has no installation text (as those written with
    the data of autonomous vehicles, which have one sensor): the first sensor in the file is used."""
    parts = [(kind, self.em712[start:start + size]) for start, size, kind, _ in datagrams(self.em712) if kind != b'#IIP']
    first = next(part[22] for kind, part in parts if kind == b'#SKM')
    self.assertEqual({part[22] for kind, part in parts if kind == b'#SKM'}, {0, 1})
    outputs = []
    for sensors in ((0, 1), (first,)):
      self.write('nav.kmall', b''.join(part for kind, part in parts if kind != b'#SKM' or part[22] in sensors))
      outputs.append(self.preprocess(self.em712, '--nav-file=nav.kmall', '--nav-file-format=13')[0])
      outputs.append(self.process('file.mb261', '-PNAVFILE:nav.kmall', '-PNAVFORMAT:13', '-PNAVHEADING:1'))
    self.assertTrue(outputs[:2] == outputs[2:], 'the survey file is different')

  def testAdjustedNavigationSpline(self):
    """Adjusted navigation that is the same as the navigation of the line changes nothing with spline interpolation."""
    output, _ = self.preprocess(self.em304)
    first_swaths = pings(output)[::2]
    self.assertEqual(len(first_swaths), 2)
    self.write('file.na0', ''.join('2021 05 02 00 00 00.000000 %.6f %.10f %.10f 0.0 0.0 0.0 0.0 0.0 0.0\n' %
                                   (ping.time, ping.longitude, ping.latitude) for ping in first_swaths))
    self.run_program('mbset', '--input=file.mb261', '-PNAVADJFILE:file.na0', '-PNAVADJMODE:1', '-PNAVADJINTERP:1')
    self.run_program('mbprocess', '--force', '--input=file.mb261')
    positions = [pings(self.read(name))[::2] for name in ('file.mb261', 'filep.mb261')]
    for before, after in zip(*positions):
      self.assertLess(distance(before, after), 0.01)

  def testFilesThatEndTooEarly(self):
    """Both programs say how many pings a file merged with the data does not cover, and nothing if it covers all."""
    self.write('own.mb261', self.preprocess(self.em304)[0])
    first, second = [ping.time for ping in pings(self.read('own.mb261'))[::2]]
    for option, parameter, message in (('nav', 'NAV', 'value of the navigation file'),
                                       ('heading', None, 'value of the heading file'),
                                       ('sensordepth', None, 'value of the sensor depth file'),
                                       (None, 'SONARDEPTH', 'value of the sonar depth file'),
                                       ('attitude', None, 'not covered by attitude data'),
                                       (None, 'ATTITUDE', 'value of the attitude file'),
                                       (None, 'TIDE', 'value of the tide file')):
      for complete, seconds in ((True, second - first + 2.0), (False, 2.0)):
        with self.subTest(option=option, parameter=parameter, complete=complete):
          self.write('values.txt', ''.join('%.6f 0.0 0.0 0.0\n' % (first - 1.0 + 0.1 * i * seconds) for i in range(11)))
          outputs = []
          if option:
            outputs.append(self.preprocess(self.em304, '--%s-file=values.txt' % option, '--%s-file-format=1' % option)[1])
          if parameter:
            self.run_program('mbset', '--input=own.mb261', '-P%sFILE:values.txt' % parameter, '-P%sFORMAT:1' % parameter)
            outputs.append(self.run_program('mbprocess', '--force', '--input=own.mb261')[1])
            os.remove(os.path.join(self.directory.name, 'own.mb261.par'))
          for output in outputs:
            if complete:
              self.assertNotIn(message, output)
            else:
              self.assertRegex(output, r'1 of 2 survey records of [\s\S]*%s\s+\(up to %.2f s' % (message, second - first - 1.0))

  def testSurveyLatency(self):
    """A time latency applied to the survey changes the time of all swaths of a ping by the same amount, and their
    positions are those of these times."""
    before, _ = self.preprocess(self.em304)
    before = swaths(before)
    after, _ = self.preprocess(self.em304, '--time-latency-constant=0.5', '--time-latency-apply-survey')
    after = swaths(after)
    self.assertEqual(len(before), len(after))
    self.assertEqual(len(after), 4)
    for old, new in zip(before, after):
      self.assertAlmostEqual(new.time - old.time, -0.5, delta=1e-5)
    # the second swath of a ping is 0.07 s and 0.3 m behind the first
    for swath in (0, 2):
      separation = distance(before[swath], before[swath + 1])
      self.assertGreater(separation, 0.2)
      self.assertAlmostEqual(distance(after[swath], after[swath + 1]), separation, delta=0.02)

  def testSurveyLatencyReadable(self):
    """All pings can be read with their sidescan after their times have changed by more than the time between two
    pings."""
    def pings_and_pixels():
      return [self.run_program('mblist', '--input=file.mb261', '--format=261', *options)[0]
              for options in (['--output-format=N'], ['--output-format=N#b', '--pixel-range=A'])]
    self.preprocess(self.em304)
    expected = pings_and_pixels()
    self.assertEqual(len(expected[0].split()), 2)
    self.assertGreater(len(expected[1].splitlines()), 1000)
    for latency in ('5', '-5'):
      with self.subTest(latency=latency):
        self.preprocess(self.em304, '--time-latency-constant=' + latency, '--time-latency-apply-survey')
        self.assertEqual(pings_and_pixels(), expected)

  def testSonarClock(self):
    """The clock of the sonar was wrong, all other data have the right time: with corrected times of the pings the soundings
    of an underwater vehicle are those that they are with the right clock, as the sonar used the motion of the right time."""
    data = vehicle(self.em304)
    expected = swaths(self.preprocess(data)[0])
    before = self.soundings()
    self.assertGreater(len(before), 1000)
    for error in (3600, -3600, 5, -5):
      with self.subTest(error=error):
        wrong = bytearray(data)
        for start, _, kind, _ in datagrams(data):
          if kind == b'#MRZ':
            struct.pack_into('<I', wrong, start + 12, struct.unpack_from('<I', data, start + 12)[0] + error)
        output, _ = self.preprocess(bytes(wrong), '--time-latency-constant=%d' % error, '--time-latency-apply-survey')
        self.assertEqual(len(swaths(output)), len(expected))
        for swath, other in zip(swaths(output), expected):
          for value, right in zip(swath, other):
            self.assertAlmostEqual(value, right, delta=0.001)
        after = self.soundings()
        self.assertEqual(len(after), len(before))
        for old, new in zip(before, after):
          self.assertAlmostEqual(new[1], old[1], delta=0.002)

  def testLatencyTable(self):
    """A time latency that changes with time, given as a table in a platform file (without its line with nan): the values of the
    motion sensor are those logged later by the latency, and the swaths are earlier by it. mbmakeplatform can read the table
    that it writes."""
    self.write('file.kmall', self.em712)
    self.run_program('mbmakeplatform', '--swath=file.kmall', '--swath-format=261', '--output=file.plf')
    sensor = re.search('^SOURCE_ROLLPITCH +([0-9]+)', self.read('file.plf').decode(), re.MULTILINE).group(1)
    time = swaths(self.em712)[0].time
    self.write('latency.txt', '# time (s), latency (s)\n%.6f 0.5\n%.6f nan\n%.6f 1.0\n%.6f 2.0\n' %
               (time - 10, time - 5, time, time + 10))
    for number, name in ((sensor, 'motion.plf'), ('0', 'sonar.plf')):
      self.run_program('mbmakeplatform', '--input=file.plf', '--modify-sensor=' + number,
                       '--modify-time-latency-model=latency.txt', '--output=' + name)
      self.run_program('mbmakeplatform', '--input=' + name, '--output=copy_' + name)
      self.assertEqual(self.read(name).decode().count('## Seconds, Seconds\n'), 3)

    ping, = pings(self.preprocess(self.em712, '--platform-file=copy_motion.plf')[0])
    sample = interpolate(samples(self.em712, 1), time + 1.0 / (1 - 0.1))  # the latency grows by 0.1 s in each second
    self.assertGreater(abs(sample.pitch - interpolate(samples(self.em712, 1), time + 1.0).pitch), 0.05)
    self.assertAlmostEqual(ping.roll, sample.roll + 0.28, delta=0.012)
    self.assertAlmostEqual(ping.pitch, sample.pitch - 0.14, delta=0.012)

    swath, = swaths(self.preprocess(self.em712, '--platform-file=copy_sonar.plf')[0])
    self.assertAlmostEqual(swath.time, time - 1.0, delta=1e-5)

  def testEmptyLatencyTable(self):
    """mbmakeplatform stops with a message if the file for a table of time latencies has no values."""
    self.write('file.kmall', self.em712)
    self.run_program('mbmakeplatform', '--swath=file.kmall', '--swath-format=261', '--output=file.plf')
    self.write('latency.txt', '# time (s), latency (s)\n')
    for option in (['--modify-sensor=0', '--modify-time-latency-model=latency.txt'],
                   ['--add-sensor-position', '--sensor-time-latency-model=latency.txt', '--end-sensor']):
      with self.subTest(option=option):
        result = subprocess.run([os.path.join(self.programs, 'mbmakeplatform'), '--input=file.plf', '--output=new.plf'] + option,
                                cwd=self.directory.name, stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('No time latency values read from: latency.txt', result.stderr)
        self.assertFalse(os.path.exists(os.path.join(self.directory.name, 'new.plf')))

  def testCombinedOptions(self):
    """The options that name the data for a time latency add up, in any order. If the navigation and the survey data have the
    same latency, the positions do not change."""
    latency = '--time-latency-constant=0.5'
    for names in (('nav', 'survey'), ('heading', 'survey'), ('survey', 'all-ancilliary')):
      options = ['--time-latency-apply-' + name for name in names]
      with self.subTest(options=options):
        outputs = [self.preprocess(self.em712, latency, *order)[0] for order in (options, options[::-1])]
        self.assertTrue(outputs[0] == outputs[1], 'the order of the options changes the survey file')
    expected, = pings(self.preprocess(self.em712)[0])
    ping, = pings(self.preprocess(self.em712, latency, '--time-latency-apply-nav', '--time-latency-apply-survey')[0])
    self.assertAlmostEqual(ping.time, expected.time - 0.5, delta=1e-5)
    self.assertLess(distance(ping, expected), 0.03)

  def testFilterWithoutLength(self):
    """An option that names the data for a filter has no effect without --filter, and a message says so."""
    expected, _ = self.preprocess(self.em712)
    for name in ('nav', 'heading', 'attitude'):
      with self.subTest(name=name):
        output, messages = self.preprocess(self.em712, '--filter-apply-' + name)
        self.assertTrue(output == expected, 'the survey file is different')
        self.assertIn('no data are filtered', messages)

  def testUnknownSensor(self):
    """The platform model of this file has the sensors 0 to 5. With a higher number the program used values from outside of
    its table of sensors, or no offsets, without a message."""
    self.write('file.kmall', self.em304)
    for name in ('nav', 'sensordepth', 'heading', 'attitude', 'platform-target'):
      with self.subTest(name=name):
        self.run_program('mbpreprocess', '--input=file.kmall', '--format=261', '--%s-sensor=5' % name)
        with self.assertRaisesRegex(AssertionError, 'The platform has no sensor 6: its 6 sensors have the numbers 0 to 5'):
          self.run_program('mbpreprocess', '--input=file.kmall', '--format=261', '--%s-sensor=6' % name)

  def testPlatformWithoutSonar(self):
    """If a platform file does not say which sensor is the sonar, a message says that its offsets are not used."""
    self.write('file.kmall', self.em712)
    self.run_program('mbmakeplatform', '--swath=file.kmall', '--swath-format=261', '--output=file.plf')
    platform = self.read('file.plf').decode()
    self.write('unmarked.plf', re.sub('SOURCE_BATHYMETRY.*\n', '', platform))
    expected, messages = self.preprocess(self.em712, '--platform-file=file.plf')
    self.assertNotIn('SOURCE_BATHYMETRY', messages)
    _, messages = self.preprocess(self.em712, '--platform-file=unmarked.plf')
    self.assertIn('SOURCE_BATHYMETRY', messages)
    output, messages = self.preprocess(self.em712, '--platform-file=unmarked.plf', '--platform-target-sensor=0')
    self.assertNotIn('SOURCE_BATHYMETRY', messages)
    self.assertTrue(output == expected, 'the survey file is different')

  def testSensorNavigation(self):
    """The navigation files of the sensors have a row for each ping, and the survey file is the same with them. The
    receivers of this ship are at the reference point of the vessel, and the first offset of the sonar is the transmit
    array, whose depth the ping has."""
    expected, _ = self.preprocess(self.em304)
    output, _ = self.preprocess(self.em304, '--output-sensor-fnv')
    self.assertTrue(output == expected, 'the survey file is different')
    first_swaths = swaths(output)[::2]
    self.assertEqual(len(first_swaths), 2)
    sonar = [line.split() for line in self.read('sensor_00_00_30.fnv').decode().splitlines()]
    receiver = [line.split() for line in self.read('sensor_01_00_70.fnv').decode().splitlines()]
    self.assertEqual(len(sonar), 2)
    self.assertEqual(len(receiver), 2)
    for swath, sonar_row, receiver_row in zip(first_swaths, sonar, receiver):
      self.assertAlmostEqual(float(sonar_row[6]), swath.time, delta=1e-5)
      self.assertAlmostEqual(float(sonar_row[11]), swath.depth, delta=0.001)
      position = Fix(float(receiver_row[6]), float(receiver_row[8]), float(receiver_row[7]))
      self.assertLess(distance(position, swath), 0.01)

  def testSoundSpeedKept(self):
    """Without a sound speed file, the options for its source keep the sound speed in the data."""
    expected, _ = self.preprocess(self.em712, '--recalculate-bathymetry')
    for option in ('--soundspeed-async=19', '--soundspeed-sensor=0'):
      output, messages = self.preprocess(self.em712, option)
      self.assertTrue(output == expected, option + ' changes the survey file')
      self.assertIn('the sound speed in the survey data is kept', messages)

  def testGapsInFiles(self):
    """mbpreprocess says how many pings are in a gap of a file merged with the data, but nothing if the values are always as
    far apart. A sound speed file that ends too early is reported like the other files."""
    first, second = [ping.time for ping in pings(self.preprocess(self.em304)[0])[::2]]
    for option, name in (('nav', 'navigation'), ('heading', 'heading'), ('sensordepth', 'sensor depth'),
                         ('soundspeed', 'sound speed')):
      for description, step, skipped, message in (
          ('complete', 0.5, (0.0, 0.0), None),
          ('gap', 0.5, (second - 2.0, second + 2.0), r'1 of 2 survey records of file\.kmall are in a gap of the %s file' % name),
          ('coarse', 4.0, (0.0, 0.0), None),
          ('short', 0.5, (second - 1.0, second + 9.0),
           r'1 of 2 survey records of file\.kmall are before the first or after the last\s+value of the %s file' % name)):
        with self.subTest(option=option, description=description):
          times = [first - 4.0 + step * i for i in range(int((second - first + 12.0) / step))]
          self.write('values.txt', ''.join('%.6f %s\n' % (time, '1500.0 0.0 0.0' if option == 'soundspeed' else '0.0 0.0 0.0')
                                           for time in times if not skipped[0] < time < skipped[1]))
          _, messages = self.preprocess(self.em304, '--%s-file=values.txt' % option, '--%s-file-format=1' % option)
          if message:
            self.assertRegex(messages, message)
          else:
            self.assertNotIn('value of the %s file' % name, messages)
            self.assertNotIn('in a gap', messages)

  def testSameOutputFile(self):
    """Two input files of the same name in different directories have the same output file if it goes to another directory. The
    program stops before it writes the first one, which the second one would replace."""
    for name in ('one', 'two', 'out'):
      os.mkdir(os.path.join(self.directory.name, name))
    self.write('one/line.kmall', self.em304)
    self.write('two/line.kmall', self.em712)
    self.write('list.mb-1', 'one/line.kmall 261\ntwo/line.kmall 261\n')
    with self.assertRaisesRegex(AssertionError, r'<one/line\.kmall> and <two/line\.kmall> have the same output file'):
      self.run_program('mbpreprocess', '--input=list.mb-1', '--format=-1', '--output-directory=out')
    self.assertEqual(os.listdir(os.path.join(self.directory.name, 'out')), [])
    # one file that is listed twice, with two ways to write its path, is not two files
    self.write('twice.mb-1', 'one/line.kmall 261\n%s/one/../one/line.kmall 261\n' % self.directory.name)
    self.run_program('mbpreprocess', '--input=twice.mb-1', '--format=-1', '--output-directory=out')
    self.assertEqual(len(swaths(self.read('out/line.mb261'))), 4)
    self.run_program('mbpreprocess', '--input=list.mb-1', '--format=-1')
    self.assertEqual(len(swaths(self.read('one/line.mb261'))), 4)
    self.assertEqual(len(swaths(self.read('two/line.mb261'))), 1)

  def testSensorNotInFile(self):
    """If the file has no records of the navigation or heading source that the user has chosen, the pings keep their own values
    and a message says so."""
    data = b''.join(self.em304[start:start + size] for start, size, kind, _ in datagrams(self.em304)
                    if kind != b'#SKM' or self.em304[start + 22] == 1)
    for option, value in (('nav', 'navigation'), ('heading', 'heading')):
      message = 'no %s data were found in records of type 29 (--%s-async) of file.kmall' % (value, option)
      with self.subTest(option=option):
        self.assertIn(message, self.preprocess(data, '--%s-async=29' % option)[1])
        self.assertNotIn(message, self.preprocess(self.em304, '--%s-async=29' % option)[1])

  def testPlatformWithOneArray(self):
    """A message says that the offsets of a sonar with a transmit and a receive array are missing for one of them."""
    self.write('file.kmall', self.em304)
    self.run_program('mbmakeplatform', '--swath=file.kmall', '--swath-format=261', '--output=file.plf')
    platform = self.read('file.plf').decode()
    self.assertNotIn('only one set of offsets', self.preprocess(self.em304, '--platform-file=file.plf')[1])
    platform, number = re.subn(r'(SENSOR_NUM_OFFSETS +0 +)2', r'\g<1>1', platform)
    self.assertEqual(number, 1)
    self.write('file.plf', re.sub(r'OFFSET_\w+ +0 +1 .*\n', '', platform))
    self.assertIn('only one set of offsets for the sonar', self.preprocess(self.em304, '--platform-file=file.plf')[1])

  def testSoundSpeedFactor(self):
    """--kluge-soundspeed-tweak changes the data like a file with the sound speed of each swath times the factor, also in the
    second swath of a ping, and mbprocess puts the soundings at the same places."""
    place = HEADING + 4  # of the sound speed in a #MRZ datagram
    for name, data in (('EM 304', self.em304), ('EM 712', self.em712)):
      with self.subTest(name=name):
        speeds = [(time, *struct.unpack_from('<f', data, start + place))
                  for start, _, kind, time in datagrams(data) if kind == b'#MRZ']
        self.write('values.txt', ''.join('%.6f %.6f\n' % (time, 1.01 * speed) for time, speed in sorted(speeds)))
        results = []
        for options in ((), ('--soundspeed-file=values.txt', '--soundspeed-file-format=1'), ('--kluge-soundspeed-tweak=1.01',)):
          output, _ = self.preprocess(data, *options)
          self.run_program('mbsvplist', '--input=file.mb261', '--format=261', '-P')
          self.run_program('mbprocess', '--force', '--input=file.mb261')
          listing, _ = self.run_program('mblist', '--input=filep.mb261', '--format=261', '--output-format=DEz', '--beam-range=A')
          results.append(([speed for start, _, kind, _ in datagrams(output) if kind == b'#MRZ'
                           for speed in struct.unpack_from('<f', output, start + place)],
                          [[float(value) for value in line.split()] for line in listing.splitlines()]))
        unchanged, with_file, with_factor = results
        self.assertEqual(len(with_factor[1]), len(unchanged[1]))
        for speed, expected in zip(with_factor[0], with_file[0]):
          self.assertAlmostEqual(speed, expected, delta=0.01)
        for sounding, expected in zip(with_factor[1], with_file[1]):
          for value, value_expected in zip(sounding, expected):
            self.assertAlmostEqual(value, value_expected, delta=0.02)
        self.assertGreater(max(abs(value - before) for sounding, sounding_before in zip(with_file[1], unchanged[1])
                               for value, before in zip(sounding, sounding_before)), 0.5)  # not without effect


if __name__ == '__main__':
  unittest.main()
