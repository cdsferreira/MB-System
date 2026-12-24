#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of mbpreprocess with several KMALL (format 261) files in one datalist.

What a file gives must not depend on the other files of the datalist or on their order.
The data are two pings of an EM 304 (NOAA Ship Okeanos Explorer, cruise EX2101, whole
datagrams copied from the raw file); the other files are made from it with later times.
The motion data of this file start after its first ping and end before the last echoes of
the second one, which may use the motion data of the files before and after it. So the
latest file of a datalist must give the same as when it is processed alone, byte by byte,
except for its first ping, and all files must give the same in every order of the datalist.
"""

import lzma
import os
import struct
import subprocess
import tempfile
import unittest


def datagrams(data):
  """Start, size, kind and time (s) of each datagram of a KMALL or format 261 file."""
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    seconds, nanoseconds = struct.unpack_from('<II', data, start + 12)
    yield start, size, kind, seconds + 1e-9 * nanoseconds
    start += size


def later(data, seconds):
  """The KMALL file with all its data recorded a number of seconds later."""
  data = bytearray(data)

  def shift(offset):
    struct.pack_into('<I', data, offset, struct.unpack_from('<I', data, offset)[0] + seconds)

  for start, _, kind, _ in datagrams(bytes(data)):
    shift(start + 12)
    if kind == b'#SKM':
      info_size, _, _, _, samples, sample_size = struct.unpack_from('<HBBHHH', data, start + 20)
      for i in range(samples):
        shift(start + 20 + info_size + i * sample_size + 8)
  return bytes(data)


def with_sensor_depth(data, depth):
  """The KMALL file with the sensor depth (m) of a depth sensor (#SDE) at each second of its motion data."""
  text = b'$KMXDR,P,%.2f,M,DEPTH' % depth
  size = 20 + 8 + 4 * 4 + 2 * 8 + len(text) + 4
  added = b''
  for start, _, kind, _ in datagrams(data):
    if kind == b'#SKM':
      seconds = struct.unpack_from('<I', data, start + 12)[0]
      added += struct.pack('<I4sBBHII', size, b'#SDE', 1, *struct.unpack_from('<BH', data, start + 9), seconds, 0)
      added += struct.pack('<HHHHffffdd', 8, 0, 0, 0, depth, depth, 0.0, 1.0, 0.0, 0.0) + text + struct.pack('<I', size)
  return data + added


def with_wrong_times(data):
  """The KMALL file with wrong times of the first sample of its motion data, a year too early, and of the last one,
  a year too late, for each of its motion sensors."""
  data = bytearray(data)
  offsets = {}
  for start, _, kind, _ in datagrams(bytes(data)):
    if kind == b'#SKM':
      info_size, _, _, _, samples, sample_size = struct.unpack_from('<HBBHHH', data, start + 20)
      first = start + 20 + info_size + 8
      offsets.setdefault(data[start + 22], []).extend(first + i * sample_size for i in range(samples))
  for places in offsets.values():
    for offset, days in ((places[0], -365), (places[-1], 365)):
      struct.pack_into('<I', data, offset, struct.unpack_from('<I', data, offset)[0] + days * 86400)
  return bytes(data)


def without_installation(data):
  """The KMALL file without its installation datagram (#IIP)."""
  return b''.join(data[start:start + size] for start, size, kind, _ in datagrams(data) if kind != b'#IIP')


def with_rejected_ping(data, ping):
  """The KMALL file with all soundings of one ping (0 or 1) marked as rejected by the sonar (detection type 2)."""
  data = bytearray(data)
  starts = sorted((time, start) for start, _, kind, time in datagrams(bytes(data)) if kind == b'#MRZ')
  for _, start in starts[2 * ping:2 * ping + 2]:  # two swaths
    info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
    size, (sectors, sector_size) = struct.unpack_from('<H', data, info)[0], struct.unpack_from('<2H', data, info + 92)
    receiver = info + size + sectors * sector_size
    size, soundings, _, sounding_size = struct.unpack_from('<4H', data, receiver)
    extra, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
    for i in range(soundings + extra):
      data[receiver + size + classes * class_size + i * sounding_size + 3] = 2
  return bytes(data)


def without_first_ping(mb261):
  """The datagrams of a format 261 file without those of its first ping."""
  first = min(time for _, _, kind, time in datagrams(mb261) if kind == b'#MRZ')
  return [mb261[start:start + size] for start, size, _, time in datagrams(mb261) if time > first + 0.5]


class KmallDatalistTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    cls.programs = os.path.abspath('../../src/utilities')
    cls.testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    with lzma.open(os.path.join(cls.testdata, 'mb261', 'EX2101_0351_cut.kmall.xz')) as f:
      cls.kmall = f.read()

  def preprocess(self, files, options=()):
    """Run mbpreprocess on a datalist of files (name, format, content): its output files and its messages."""
    env = dict(os.environ)
    env['PATH'] = self.programs + os.pathsep + env.get('PATH', '')
    with tempfile.TemporaryDirectory() as directory:
      for name, _, content in files:
        with open(os.path.join(directory, name), 'wb') as f:
          f.write(content)
      with open(os.path.join(directory, 'list.mb-1'), 'w') as f:
        f.write(''.join('%s %d\n' % (name, mbformat) for name, mbformat, _ in files))
      messages = subprocess.run([os.path.join(self.programs, 'mbpreprocess'), '--input=list.mb-1', '--format=-1',
                                 *options], cwd=directory, env=env, check=True, stdout=subprocess.DEVNULL,
                                stderr=subprocess.PIPE, universal_newlines=True).stderr
      outputs = {}
      for name in set(os.listdir(directory)) - {name for name, _, _ in files} - {'list.mb-1'}:
        with open(os.path.join(directory, name), 'rb') as f:
          outputs[name] = f.read()
    return outputs, messages

  def checkOrders(self, files, orders):
    """The outputs of files (given in time order) are the same in every order of the datalist, and those of the
    latest file are the same as from this file alone. Returns the messages of each run."""
    alone = self.preprocess(files[-1:])[0]
    outputs, messages = zip(*[self.preprocess([files[i] for i in order]) for order in orders])
    for name in outputs[0]:
      for output, order in zip(outputs, orders):
        self.assertTrue(output.get(name) == outputs[0][name], '%s in the order %s of the files' % (name, order))
    name = files[-1][0].replace('.kmall', '.mb261')
    expected = without_first_ping(alone[name])
    self.assertEqual(sum(datagram[4:8] == b'#MRZ' for datagram in expected), 2)
    self.assertTrue(without_first_ping(outputs[0][name]) == expected, name + ' is not the same as from the file alone')
    return messages

  def testMotionDataWithoutPositions(self):
    """The first motion system of this ship logs no positions. If its data are chosen, each sample gets a position
    interpolated from the positions in the file, so that the pings are placed as with the data of the second one."""
    options = ['--%s-async=29' % value for value in ('nav', 'heading', 'attitude')]
    navigation = []
    for outputs in (self.preprocess([('line.kmall', 261, self.kmall)], options)[0],
                    self.preprocess([('line.kmall', 261, self.kmall)])[0]):
      lines = outputs['line.mb261.fnv'].decode().splitlines()
      navigation.append([[float(value) for value in line.split()[7:9]] for line in lines if line[0] != '#'])
    self.assertEqual([len(positions) for positions in navigation], [2, 2])
    for position, expected in zip(*navigation):
      self.assertAlmostEqual(position[0], expected[0], delta=0.00001)  # degrees, 1 m
      self.assertAlmostEqual(position[1], expected[1], delta=0.00001)

  def testOrderOfFiles(self):
    files = [('first.kmall', 261, self.kmall), ('second.kmall', 261, later(self.kmall, 3600)),
             ('third.kmall', 261, later(self.kmall, 7200))]
    for messages in self.checkOrders(files, ((0, 1, 2), (2, 1, 0), (1, 2, 0))):
      self.assertNotIn('overlap', messages)

  def testWrongTimes(self):
    """A single wrong time at the start or the end does not change the place of the motion data of a file, and
    is not taken for an overlap with another file."""
    files = [('first.kmall', 261, self.kmall), ('second.kmall', 261, with_wrong_times(later(self.kmall, 3600))),
             ('third.kmall', 261, later(self.kmall, 7200))]
    for messages in self.checkOrders(files, ((0, 1, 2), (2, 1, 0))):
      self.assertNotIn('overlap', messages)

  def testOverlappingFiles(self):
    """Files recorded at the same time are named in a warning."""
    files = [('one.kmall', 261, self.kmall + later(self.kmall, 200)), ('other.kmall', 261, later(self.kmall, 100))]
    self.assertRegex(self.preprocess(files)[1], r'(?s)Warning:.*overlap in time.*one\.kmall\n +other\.kmall\n')

  def testPlatformModelOfEachFile(self):
    """Each file is processed with the array offsets of its own installation datagram."""
    offsets = b'TRAI_TX1:N=0;X=6.167;Y=1.814;Z=6.797;R=0.210;P=-0.007;H=359.945;'
    self.assertEqual(self.kmall.count(offsets), 1)
    other = self.kmall.replace(offsets, b'TRAI_TX1:N=0;X=9.167;Y=2.814;Z=5.797;R=1.210;P=-0.507;H=358.945;')
    files = [('first.kmall', 261, self.kmall), ('second.kmall', 261, later(self.kmall, 3600)),
             ('other.kmall', 261, later(other, 7200))]
    messages = self.checkOrders(files, ((0, 1, 2), (2, 1, 0)))
    # a model that is the same as that of the file before is not announced again
    announced = [[line.split()[-1] for line in message.splitlines() if line.startswith('Platform model extracted')]
                 for message in messages]
    self.assertEqual(announced, [['first.kmall', 'other.kmall'], ['other.kmall', 'second.kmall']])

  def testFileWithoutInstallation(self):
    """A file without an installation datagram does not get the model of another file, and a warning names it."""
    files = [('first.kmall', 261, self.kmall), ('second.kmall', 261, without_installation(later(self.kmall, 3600)))]
    for messages in self.checkOrders(files, ((0, 1), (1, 0))):
      self.assertRegex(messages, r'Warning: no installation datagram \(#IIP\) was found in second\.kmall')
      self.assertEqual(messages.count('no installation datagram'), 1)

  def testPingWithoutValidSoundings(self):
    """The sidescan pixel size (#XMS) is made from the depths of the ping. A ping without valid soundings keeps that
    of the ping before, or has none yet, and does not take it from soundings left in memory by other pings or files."""
    def pixel_sizes(*files):
      mb261 = self.preprocess(files)[0]['last.mb261']
      return [struct.unpack_from('<f', mb261, start + 24)[0] for start, _, kind, _ in datagrams(mb261) if kind == b'#XMS']

    before = ('before.kmall', 261, self.kmall)
    first, second = pixel_sizes(('last.kmall', 261, later(self.kmall, 3600)))
    self.assertGreater(min(first, second), 1.0)
    for ping, expected in ((0, [0.0, second]), (1, [first, first])):
      last = ('last.kmall', 261, with_rejected_ping(later(self.kmall, 3600), ping))
      with self.subTest(rejected_ping=ping):
        self.assertEqual(pixel_sizes(last), expected)
        self.assertEqual(pixel_sizes(before, last), expected)

  def testFormatOfEachFile(self):
    """Each file is read in its own format, and gets the data of the sources that this format has."""
    def read(*path):
      with open(os.path.join(self.testdata, *path), 'rb') as f:
        return f.read()

    # format 71 has no sources of its own, so nothing of the other files may be merged into it
    files = [('TN136HS.309.mb71', 71, read('mb71', 'TN136HS.309.snipped.mb71')),
             ('0008_METEOR_EM122.all', 58, read('mb58', '0008_20111219_210356_METEOR_EM122.snipped.all')),
             ('last.kmall', 261, self.kmall)]
    orders = ((0, 1, 2), (2, 1, 0), (1, 2, 0))
    self.checkOrders(files, orders)
    outputs, _ = self.preprocess(files)
    for file, navigation in ((files[0], 'TN136HS.309r.mb71.fnv'), (files[1], '0008_METEOR_EM122.mb59.fnv')):
      alone, _ = self.preprocess([file])
      self.assertEqual(len(alone[navigation].splitlines()), 3)
      self.assertEqual(outputs.get(navigation), alone[navigation])

  def testSensorDepthOfOtherFiles(self):
    """A file without a depth sensor of its own keeps the transducer depths that the sonar logged."""
    def pings(outputs, name):
      mb261 = outputs[name]
      return [mb261[start:start + size] for start, size, kind, _ in datagrams(mb261) if kind == b'#MRZ']

    ship = ('ship.kmall', 261, self.kmall)
    vehicle = ('vehicle.kmall', 261, later(self.kmall, 3600))
    vehicle_with_sensor = ('vehicle.kmall', 261, with_sensor_depth(vehicle[2], 100.0))
    self.checkOrders([ship, vehicle_with_sensor], ((0, 1), (1, 0)))
    outputs, _ = self.preprocess([ship, vehicle_with_sensor])
    self.assertNotEqual(pings(outputs, 'vehicle.mb261'), pings(self.preprocess([vehicle])[0], 'vehicle.mb261'))
    self.assertTrue(pings(outputs, 'ship.mb261') == pings(self.preprocess([ship])[0], 'ship.mb261'))

  def testOtherFormats(self):
    # Files of older formats without navigation, motion or sensor depth records keep their own values if the
    # datalist also has a KMALL file with such records.
    for name, mbformat, directory in (('tahoe_98_134.0.em1000.mb51', 51, 'mb51'),
                                      ('TN136HS.309.snipped.mb56', 56, 'mb56')):
      with open(os.path.join(self.testdata, directory, name), 'rb') as f:
        files = [('vehicle.kmall', 261, with_sensor_depth(self.kmall, 1000.0)), (name, mbformat, f.read())]
      alone = self.preprocess(files[1:])[0]
      together = self.preprocess(files)[0]
      self.assertIn('vehicle.mb261', together)
      for output in alone:
        # the .inf file has the name of the folder
        if not output.endswith('.inf'):
          self.assertTrue(alone[output] == together[output], output)

  def testSensorDepthOfTwoVehicles(self):
    """The data of depth sensors are put in time order too."""
    files = [('first.kmall', 261, with_sensor_depth(self.kmall, 100.0)),
             ('second.kmall', 261, with_sensor_depth(later(self.kmall, 3600), 200.0))]
    self.checkOrders(files, ((0, 1), (1, 0)))

  def testPlatformWithoutDepthSensor(self):
    """A message says that the platform file of a vehicle with a depth sensor has no source of the depth."""
    for data, expected in ((self.kmall, False), (with_sensor_depth(self.kmall, 100.0), True)):
      with tempfile.TemporaryDirectory() as directory:
        platform = os.path.join(directory, 'own.plf')
        with open(os.path.join(directory, 'file.kmall'), 'wb') as f:
          f.write(data)
        subprocess.run([os.path.join(self.programs, 'mbmakeplatform'), '--swath=file.kmall', '--swath-format=261',
                        '--output=own.plf'], cwd=directory, check=True, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
        with open(platform) as f:
          lines = [line for line in f if not line.startswith('SOURCE_DEPTH')]
        with open(platform, 'w') as f:
          f.writelines(lines)
        messages = self.preprocess([('file.kmall', 261, data)], ['--platform-file=' + platform])[1]
        self.assertEqual(expected, 'SOURCE_DEPTH' in messages)


if __name__ == '__main__':
  unittest.main()
