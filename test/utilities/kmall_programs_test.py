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
import shutil
import struct
import subprocess
import tempfile
import time
import unittest


def run(*args, cwd, check=True, output='stdout'):
  """Runs a program of the build and returns what it prints. The programs that it starts are also those of the build."""
  programs = os.path.abspath('../../src/utilities')
  env = dict(os.environ, PATH=programs + os.pathsep + os.environ.get('PATH', ''))
  process = subprocess.run([os.path.join(programs, args[0])] + list(args[1:]), cwd=cwd, env=env,
                           capture_output=True, text=True, errors='replace')
  if check and process.returncode:
    raise AssertionError('%s failed (%d): %s' % (' '.join(args), process.returncode, process.stderr[-1000:]))
  return getattr(process, output)


def soundings(data):
  """The bytes of each sounding in each #MRZ datagram."""
  swaths = []
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    if kind == b'#MRZ':
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      info_size, = struct.unpack_from('<H', data, info)
      sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
      receiver = info + info_size + sectors * sector_size
      receiver_size, number, _, length = struct.unpack_from('<4H', data, receiver)
      _, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
      first = receiver + receiver_size + classes * class_size
      swaths.append([bytes(data[first + i * length:first + (i + 1) * length]) for i in range(number)])
    start += size
  return swaths


def mrz_datagrams(data):
  """The bytes of each #MRZ datagram."""
  datagrams = []
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    if kind == b'#MRZ':
      datagrams.append(data[start:start + size])
    start += size
  return datagrams


def without_soundings(datagram):
  """A #MRZ datagram with all soundings rejected."""
  datagram = bytearray(datagram)
  info = 24 + struct.unpack_from('<H', datagram, 24)[0]
  info_size, = struct.unpack_from('<H', datagram, info)
  sectors, sector_size = struct.unpack_from('<2H', datagram, info + 92)
  receiver = info + info_size + sectors * sector_size
  receiver_size, number, _, sounding_size = struct.unpack_from('<4H', datagram, receiver)
  _, classes, class_size = struct.unpack_from('<3H', datagram, receiver + 26)
  first = receiver + receiver_size + classes * class_size
  for i in range(number):
    datagram[first + i * sounding_size + 3] = 2  # type of detection
  return bytes(datagram)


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
    swaths = mrz_datagrams(self.data)
    data = self.data
    for swath in swaths[-2:]:  # both swaths of the last ping
      data = data.replace(swath, without_soundings(swath))
    with open(os.path.join(self.dir, 'lost.kmall'), 'wb') as f:
      f.write(data)
    text = run('mbinfo', '-F261', '-Ilost.kmall', cwd=self.dir)
    first, last = [float(v) for v in re.findall(r' Depth: +(\S+) meters', text)]
    self.assertGreater(first, 890.0)
    self.assertGreater(last, 890.0)

  @staticmethod
  def utm(longitude, latitude, zone):
    """The UTM position (WGS 84) of a longitude and latitude north of the equator, from the series of Krueger."""
    f = 1.0 / 298.257223563
    n = f / (2.0 - f)
    e = 2.0 * math.sqrt(n) / (1.0 + n)
    scale = 0.9996 * 6378137.0 / (1.0 + n) * (1.0 + n**2 / 4.0 + n**4 / 64.0)
    alpha = (n / 2.0 - 2.0 * n**2 / 3.0 + 5.0 * n**3 / 16.0, 13.0 * n**2 / 48.0 - 3.0 * n**3 / 5.0, 61.0 * n**3 / 240.0)
    delta = math.radians(longitude - (6 * zone - 183))
    sine = math.sin(math.radians(latitude))
    t = math.sinh(math.atanh(sine) - e * math.atanh(e * sine))
    xi = math.atan2(t, math.cos(delta))
    eta = math.atanh(math.sin(delta) / math.hypot(1.0, t))
    x = eta + sum(a * math.cos(2 * j * xi) * math.sinh(2 * j * eta) for j, a in enumerate(alpha, 1))
    y = xi + sum(a * math.sin(2 * j * xi) * math.cosh(2 * j * eta) for j, a in enumerate(alpha, 1))
    return 500000.0 + scale * x, scale * y

  def testMblistProjectedPositions(self):
    """Easting and northing of the soundings and pixels are those of their longitudes and latitudes."""
    for selection in '-MA', '-NA':
      rows = self.rows('mblist', '-F261', '-Iraw.mb261', '-JU', selection, '-OXY^X^Y')
      self.assertGreater(len(rows), 3000)
      for longitude, latitude, easting, northing in rows:
        x, y = self.utm(longitude, latitude, 17)
        self.assertAlmostEqual(x, easting, delta=0.005)
        self.assertAlmostEqual(y, northing, delta=0.005)

  def testMbswath2lasPositions(self):
    """The points of a projected LAS file are the good soundings at their projected positions. The program reads
    the reduced *.fbt file, in which the distances and depths are rounded by some centimeters."""
    run('mbswath2las', '-F261', '-Iraw.kmall', '-JU', '-Oraw.las', cwd=self.dir)
    with open(os.path.join(self.dir, 'raw.las'), 'rb') as f:
      las = f.read()
    points, = struct.unpack_from('<I', las, 96)
    length, = struct.unpack_from('<H', las, 105)
    scale = struct.unpack_from('<3d', las, 131)
    offset = struct.unpack_from('<3d', las, 155)
    rows = [row for row in self.rows('mblist', '-F261', '-Iraw.kmall', '-MA', '-OXYz#') if row[2] > 0.0]
    self.assertEqual(len(rows), (len(las) - points) // length)
    for i, (longitude, latitude, depth, _) in enumerate(rows):
      xyz = [s * v + o for s, v, o in zip(scale, struct.unpack_from('<3i', las, points + i * length), offset)]
      expected = self.utm(longitude, latitude, 17) + (-depth, )
      for a, b in zip(xyz, expected):
        self.assertAlmostEqual(a, b, delta=0.15)

  def testMblistCenterPixel(self):
    """mblist -Ob gives the sidescan of the pixel nearest to the track, values in dB below zero too."""
    em1000 = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb51', 'tahoe_98_134.0.em1000.mb51')
    for path, kind in ('raw.mb261', '261'), (em1000, '51'):
      with self.subTest(format=kind):
        nearest = {}
        for time, value, distance in self.rows('mblist', '-F' + kind, '-I' + path, '-NA', '-OMbd'):
          if time not in nearest or abs(distance) < abs(nearest[time][1]):
            nearest[time] = value, distance
        self.assertEqual(len(nearest), 2)
        self.assertEqual(self.rows('mblist', '-F' + kind, '-I' + path, '-OMb'),
                         [[time, value] for time, (value, _) in sorted(nearest.items())])

  def testMblistAveragesPings(self):
    """mblist -P2 gives one ping with the averages of the two pings."""
    first, second = self.rows('mblist', '-F261', '-Iraw.mb261', '-OMXYcC')
    average, = self.rows('mblist', '-F261', '-Iraw.mb261', '-P2', '-OMXYcC')
    self.assertNotAlmostEqual(first[3], second[3], delta=0.01)
    for i, delta in enumerate((1.0e-5, 1.0e-8, 1.0e-8, 0.0002, 0.0002)):
      self.assertAlmostEqual(average[i], 0.5 * (first[i] + second[i]), delta=delta)
    pings = {}
    for time, beam, depth, distance in self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OM#zD'):
      pings.setdefault(int(beam), []).append((depth, distance))
    rows = self.rows('mblist', '-F261', '-Iraw.mb261', '-P2', '-MA', '-O#zD')
    self.assertEqual({int(row[0]) for row in rows}, set(pings))
    for beam, depth, distance in rows:
      values = pings[int(beam)]
      self.assertAlmostEqual(depth, sum(v[0] for v in values) / len(values), delta=0.0002)
      self.assertAlmostEqual(distance, sum(v[1] for v in values) / len(values), delta=0.0002)

  def testMblistAveragesPingsWithoutSoundings(self):
    """mblist -P2 goes on after an average without any good sounding, and gives a last ping that is left over."""
    swaths = mrz_datagrams(self.data)
    head = self.data[:self.data.index(swaths[0])]
    start, = struct.unpack_from('<I', swaths[0], 12)
    number, = struct.unpack_from('<H', swaths[0], 26)

    def ping(i):
      """A copy of the first or second ping, 10 s and one number after the ping before. The first two lose their soundings."""
      datagrams = b''
      for swath in swaths[i % 2 * 2:i % 2 * 2 + 2]:
        swath = bytearray(without_soundings(swath) if i < 2 else swath)
        struct.pack_into('<I', swath, 12, start + 10 * i)
        struct.pack_into('<H', swath, 26, number + i)
        datagrams += swath
      return datagrams

    for name, first in ('gap.kmall', 0), ('good.kmall', 2):
      with open(os.path.join(self.dir, name), 'wb') as f:
        f.write(head + b''.join(ping(i) for i in range(first, 5)))
    for fields, pings, averages in ('-OMXYH', 5, 3), ('-OMz', 3, 2), ('-OMB', 3, 2), ('-OMb', 3, 2):
      with self.subTest(fields=fields):
        self.assertEqual(len(self.rows('mblist', '-F261', '-Igap.kmall', fields)), pings)
        self.assertEqual(len(self.rows('mblist', '-F261', '-Igap.kmall', '-P2', fields)), averages)
    # The first two pings have no altitude, and do not change that of an average with the third one. Format 71 gives minus
    # the depth of the sonar for them, as other formats do.
    run('mbcopy', '-N', '-F261/71', '-Igap.kmall', '-Ogap.mb71', cwd=self.dir)
    for name, iformat in ('gap.kmall', 261), ('gap.mb71', 71):
      with self.subTest(name=name):
        altitudes = [row[1] for row in self.rows('mblist', '-F%d' % iformat, '-I' + name, '-OMC')]
        self.assertEqual(len(altitudes), 5)
        self.assertLessEqual(max(altitudes[:2]), 0.0 if iformat == 261 else -1.0)
        self.assertGreater(min(altitudes[2:]), 500.0)
        for pings, groups in (2, ((0, 1), (2, 3), (4,))), (3, ((2,), (3, 4))):
          averages = [row[1] for row in self.rows('mblist', '-F%d' % iformat, '-I' + name, '-P%d' % pings, '-OMC')]
          self.assertEqual(len(averages), len(groups))
          for average, group in zip(averages, groups):
            self.assertAlmostEqual(average, sum(altitudes[i] for i in group) / len(group), delta=0.0002)
    for options in ('-MA', '-OM#zDE'), ('-MA', '-OM#B'), ('-NA', '-OM#bde'):
      with self.subTest(options=options):
        rows = self.rows('mblist', '-F261', '-Igap.kmall', '-P2', *options)
        self.assertGreater(len(rows), 2000)
        self.assertEqual(rows, self.rows('mblist', '-F261', '-Igood.kmall', '-P2', *options))

  def testMblistAveragesPingsWithTimeGap(self):
    """mblist -P2 gives a ping before a time gap with its own values, not with those of the ping after the gap."""
    swaths = mrz_datagrams(self.data)
    data = self.data[:self.data.index(swaths[0])]
    start, = struct.unpack_from('<I', swaths[0], 12)
    number, = struct.unpack_from('<H', swaths[0], 26)
    for i, seconds in enumerate((0, 100, 110)):
      for swath in swaths[i % 2 * 2:i % 2 * 2 + 2]:
        swath = bytearray(swath)
        struct.pack_into('<I', swath, 12, start + seconds)
        struct.pack_into('<H', swath, 26, number + i)
        data += swath
    with open(os.path.join(self.dir, 'late.kmall'), 'wb') as f:
      f.write(data)
    first, second, third = self.rows('mblist', '-F261', '-Ilate.kmall', '-OMXYc')
    single, average = self.rows('mblist', '-F261', '-Ilate.kmall', '-P2', '-OMXYc')
    self.assertEqual(first, single)
    for i, delta in enumerate((1.0e-5, 1.0e-8, 1.0e-8, 0.0002)):
      self.assertAlmostEqual(average[i], 0.5 * (second[i] + third[i]), delta=delta)

  def testMbnavlistSonarDepth(self):
    """mbnavlist gives the sonar depth that belongs to the soundings of each ping."""
    pings = self.rows('mblist', '-F261', '-Iraw.mb261', '-OMc')
    self.assertEqual(len(pings), 2)
    self.assertEqual(self.rows('mbnavlist', '-F261', '-Iraw.mb261', '-OMc'), pings)
    # navigation records in the file of the sonar: for these data the draft is the sonar depth
    records = self.rows('mbnavlist', '-F261', '-Iraw.kmall', '-N1', '-Ocph')
    self.assertGreater(max(abs(heave) for _, _, heave in records), 0.1)
    self.assertEqual([depth for depth, _, _ in records], [draft for _, draft, _ in records])

  def testMbprocessKeepsRejectedSoundings(self):
    """mbprocess leaves the values that the sonar stored for a sounding without a detection as they are."""
    run('mbset', '-F261', '-Iraw.mb261', '-POUTFILE:kept.mb261', cwd=self.dir)
    run('mbprocess', '-F261', '-Iraw.mb261', '-N', cwd=self.dir)
    values = []
    for name in 'raw.mb261', 'kept.mb261':
      with open(os.path.join(self.dir, name), 'rb') as f:
        data = f.read()
      values.append([sounding for swath in soundings(data) for sounding in swath if sounding[3] == 2])
    self.assertEqual(len(values[0]), 48)
    self.assertEqual(values[1], values[0])

  def testMbprocessCorrectionFiles(self):
    """mbprocess processes a file again after a change of a tide, static, amplitude or sidescan correction file."""
    times = [row[0] for row in self.rows('mblist', '-F261', '-Iraw.mb261', '-OM')]
    run('mbbackangle', '-F261', '-Iraw.mb261', cwd=self.dir)
    text = {'tide.txt': ''.join('%.3f 1.0\n' % t for t in (times[0] - 60.0, times[-1] + 60.0)),
            'static.txt': ''.join('%d 1.0\n' % beam for beam in range(1600))}
    for name in 'raw.mb261.aga', 'raw.mb261.sga':
      with open(os.path.join(self.dir, name)) as f:
        text[name] = f.read()
    now = time.time()
    for parameters in (('TIDEFILE:tide.txt', 'TIDEFORMAT:1'), ('STATICFILE:static.txt',),
                       ('AMPCORRFILE:raw.mb261.aga',), ('SSCORRFILE:raw.mb261.sga',)):
      with self.subTest(parameters=parameters):
        name = parameters[0].split(':')[1]
        with open(os.path.join(self.dir, name), 'w') as f:
          f.write(text[name])
        shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'corrected.mb261'))
        for old in 'corrected.mb261.par', 'correctedp.mb261':
          if os.path.exists(os.path.join(self.dir, old)):
            os.remove(os.path.join(self.dir, old))
        run('mbset', '-F261', '-Icorrected.mb261', *['-P' + parameter for parameter in parameters], cwd=self.dir)
        run('mbprocess', '-F261', '-Icorrected.mb261', cwd=self.dir)
        output = os.path.join(self.dir, 'correctedp.mb261')
        for file, age in (('corrected.mb261', 300.0), ('corrected.mb261.par', 300.0), (name, 300.0), (output, 200.0)):
          os.utime(os.path.join(self.dir, file), (now - age, now - age))
        run('mbprocess', '-F261', '-Icorrected.mb261', cwd=self.dir)
        self.assertAlmostEqual(os.path.getmtime(output), now - 200.0, delta=2.0)
        os.utime(os.path.join(self.dir, name), (now - 100.0, now - 100.0))
        run('mbprocess', '-F261', '-Icorrected.mb261', cwd=self.dir)
        self.assertGreater(os.path.getmtime(output), now - 10.0)

  def testListedNames(self):
    """The listings of mbprocess and mbset name the attitude file, the sonar depth file and the kinds of cuts."""
    shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'names.mb261'))
    for name in 'attitude.txt', 'depth.txt':
      with open(os.path.join(self.dir, name), 'w') as f:
        f.write('1619914000.0 1.0 1.0 1.0\n1619915000.0 1.0 1.0 1.0\n')
    parameters = ('ATTITUDEFILE:attitude.txt', 'ATTITUDEFORMAT:1', 'SONARDEPTHFILE:depth.txt', 'SONARDEPTHFORMAT:1',
                  'BATHCUTNUMBER:0:10', 'BATHCUTDISTANCE:3000:4000', 'BATHCUTSPEED:0:1')
    run('mbset', '-F261', '-Inames.mb261', *['-P' + parameter for parameter in parameters], cwd=self.dir)
    text = run('mbprocess', '-F261', '-Inames.mb261', '-T', cwd=self.dir, output='stderr')
    self.assertRegex(text, r'Attitude file: .*<\S*attitude.txt>')
    self.assertRegex(text, r'Sonar depth file: .*<\S*depth.txt>')
    for text in (run('mbset', '-F261', '-Inames.mb261', '-L', '-V', cwd=self.dir, output='stderr'),
                 run('mbprocess', '-F261', '-Inames.mb261', '-V', cwd=self.dir, output='stderr')):
      self.assertRegex(text, r'number +0\.0+ 10\.0')
      self.assertRegex(text, r'distance +3000\.0+ 4000\.0')
      self.assertRegex(text, r'speed +0\.0+ 1\.0')

  def testHeaveOffset(self):
    """HEAVEOFFSET changes the depths as DRAFTOFFSET does, with and without a new calculation of the bathymetry."""
    run('mbsvplist', '-F261', '-Iraw.mb261', '-O', cwd=self.dir)
    profiles = [name for name in os.listdir(self.dir) if name.endswith('.svp')]
    self.assertGreater(len(profiles), 0)

    def depths(*parameters):
      shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'heave.mb261'))
      if os.path.exists(os.path.join(self.dir, 'heave.mb261.par')):
        os.remove(os.path.join(self.dir, 'heave.mb261.par'))
      run('mbset', '-F261', '-Iheave.mb261', *['-P' + parameter for parameter in parameters], cwd=self.dir)
      run('mbprocess', '-F261', '-Iheave.mb261', '-P', cwd=self.dir)
      return {(time, beam): depth for time, beam, depth in self.rows('mblist', '-F261', '-Iheavep.mb261', '-MA', '-OM#z')}
    for recalculation in ((), ('SVPFILE:' + profiles[0], 'SVPMODE:1')):
      with self.subTest(recalculation=recalculation):
        before, heave, draft = [depths(*recalculation, *change) for change in
                                (('DRAFTOFFSET:0.0',), ('HEAVEOFFSET:1.0',), ('DRAFTOFFSET:1.0',))]
        self.assertGreater(len(before), 3000)
        for beam in before:
          self.assertAlmostEqual(heave[beam], draft[beam], delta=0.002)
        nearest = sorted(depth - before[beam] for beam, depth in heave.items())[len(before) // 2]
        self.assertAlmostEqual(nearest, 1.0, delta=0.1)

  def testLeverArm(self):
    """LEVERMODE changes the depths by the vertical part of the lever arm turned with roll and pitch."""
    before = self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OM#zRP')
    self.assertGreater(len(before), 3000)
    for x, y, z in ((5.0, 0.0, 6.0), (0.0, 20.0, 6.0), (5.0, 20.0, 6.0), (-5.0, -19.0, 0.0)):
      with self.subTest(x=x, y=y, z=z):
        shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'lever.mb261'))
        run('mbset', '-F261', '-Ilever.mb261', '-PLEVERMODE:1', '-PSONAROFFSETX:%f' % x, '-PSONAROFFSETY:%f' % y,
            '-PSONAROFFSETZ:%f' % z, cwd=self.dir)
        run('mbprocess', '-F261', '-Ilever.mb261', '-P', cwd=self.dir)
        after = self.rows('mblist', '-F261', '-Ileverp.mb261', '-MA', '-OM#z')
        self.assertEqual([row[:2] for row in after], [row[:2] for row in before])
        for (time_d, beam, depth, roll, pitch), row in zip(before, after):
          roll, pitch = math.radians(roll), math.radians(pitch)
          lever = (x * math.sin(roll) + z * math.cos(roll)) * math.cos(pitch) - y * math.sin(pitch) - z
          self.assertAlmostEqual(row[2] - depth, lever, delta=0.002)

  def testTurnOfTheShip(self):
    """New depths lie where the ship pointed when each pulse was sent, not where it pointed at the time of the ping."""
    delays = {}
    pings = []
    start = 0
    while start < len(self.data):
      size, kind = struct.unpack_from('<I4s', self.data, start)
      if kind == b'#MRZ':
        seconds, nanoseconds = struct.unpack_from('<2I', self.data, start + 12)
        info = start + 24 + struct.unpack_from('<H', self.data, start + 24)[0]
        info_size, = struct.unpack_from('<H', self.data, info)
        sectors, sector_size = struct.unpack_from('<2H', self.data, info + 92)
        first = info + info_size
        pings.append((seconds + 1.0e-9 * nanoseconds,
                      {self.data[first + i * sector_size]: struct.unpack_from('<f', self.data, first + i * sector_size + 4)[0]
                       for i in range(sectors)}))
      start += size
    for i, (swath, (time_swath, sectors)) in enumerate(zip(soundings(self.data), pings)):
      time_ping = pings[i // 2 * 2][0]
      for beam, sounding in enumerate(swath):
        delays[i // 2, len(swath) * (i % 2) + beam] = time_swath - time_ping + sectors[sounding[2]]

    # a ship that keeps its heading, and one that turns to starboard by 0.2 degrees each second
    times = [pings[0][0] + 0.1 * i for i in range(-20, 120)]
    with open(os.path.join(self.dir, 'attitude.txt'), 'w') as f:
      f.writelines('%.3f 1.0 0.5 0.0\n' % t for t in times)
    positions = []
    for name, rate in ('steady', 0.0), ('turn', 0.2):
      with open(os.path.join(self.dir, name + '.txt'), 'w') as f:
        f.writelines('%.3f %.5f\n' % (t, 88.8 + rate * (t - times[0])) for t in times)
      with open(os.path.join(self.dir, name + '.kmall'), 'wb') as f:
        f.write(self.data)
      run('mbpreprocess', '--input=%s.kmall' % name, '--format=261', '--heading-file=%s.txt' % name,
          '--heading-file-format=1', '--attitude-file=attitude.txt', '--attitude-file-format=1', cwd=self.dir)
      run('mbsvplist', '-F261', '-I%s.mb261' % name, '-P', cwd=self.dir)
      run('mbprocess', '-F261', '-I%s.mb261' % name, '-P', cwd=self.dir)
      positions.append(self.rows('mblist', '-F261', '-I%sp.mb261' % name, '-MA', '-OM#DE'))
    steady, turn = positions
    self.assertGreater(len(steady), 3000)
    self.assertEqual([row[:2] for row in turn], [row[:2] for row in steady])
    first = steady[0][0]
    for (time_ping, beam, _, before), (_, _, across, along) in zip(steady, turn):
      angle = math.radians(0.2 * delays[int(time_ping > first), int(beam)])
      self.assertAlmostEqual(along - before, -across * math.sin(angle), delta=0.1)

  def testLineAcross180Degrees(self):
    """The programs give the same for a line across 180 degrees longitude as for the line where it is."""
    data = bytearray(self.data)
    places = []
    swaths = []
    start = 0
    while start < len(data):
      size, kind = struct.unpack_from('<I4s', data, start)
      if kind == b'#MRZ':
        swaths.append(start + 24 + struct.unpack_from('<H', data, start + 24)[0] + 132)
      elif kind in (b'#SPO', b'#CPO'):
        places.append(start + 20 + struct.unpack_from('<H', data, start + 20)[0] + 20)
      elif kind == b'#SKM':
        info, _, _, _, samples, sample, _ = struct.unpack_from('<HBBHHHH', data, start + 20)
        places += [start + 20 + info + i * sample + 28 for i in range(samples)]
      start += size
    # halfway between the last swath of the first ping and the first swath of the second one
    change = 180.0 - 0.5 * sum(struct.unpack_from('<d', data, place)[0] for place in swaths[1:3])
    for place in places + swaths:
      longitude = struct.unpack_from('<d', data, place)[0] + change
      struct.pack_into('<d', data, place, longitude if longitude <= 180.0 else longitude - 360.0)

    def moved(longitude):
      return (longitude + change + 180.0) % 360.0 - 180.0

    def edits(*args):
      if os.path.exists(os.path.join(self.dir, 'line.mb261.esf')):
        os.remove(os.path.join(self.dir, 'line.mb261.esf'))
      run(*args, '--format=261', '--input=line.mb261', cwd=self.dir)
      with open(os.path.join(self.dir, 'line.mb261.esf'), 'rb') as f:
        return f.read()[1024:]

    results = []
    for swath_data, area, move in ((self.data, (0.0, 0.0), moved), (data, (change, change), float)):
      with open(os.path.join(self.dir, 'line.kmall'), 'wb') as f:
        f.write(swath_data)
      result = {}
      run('mbpreprocess', '--input=line.kmall', '--format=261', '--filter=2.0', '--filter-apply-nav', cwd=self.dir)
      result['filter'] = [[move(row[0])] + row[1:] for row in self.rows('mblist', '-F261', '-Iline.mb261', '-OXY')]
      run('mbpreprocess', '--input=line.kmall', '--format=261', cwd=self.dir)
      result['mblist'] = self.rows('mblist', '-F261', '-Iline.mb261', '-OMhsL')
      result['averages'] = [[move(row[0])] + row[1:]
                            for row in self.rows('mblist', '-F261', '-Iline.mb261', '-P2', '-OXY')]
      result['mbnavlist'] = self.rows('mbnavlist', '-F261', '-Iline.mb261', '-OMhsL')
      for parameter in 'HEADINGMODE:1', 'BATHCUTSPEED:0:100':
        if os.path.exists(os.path.join(self.dir, 'line.mb261.par')):
          os.remove(os.path.join(self.dir, 'line.mb261.par'))
        run('mbset', '-F261', '-Iline.mb261', '-P' + parameter, cwd=self.dir)
        run('mbprocess', '-F261', '-Iline.mb261', '-P', cwd=self.dir)
        result[parameter] = self.rows('mblist', '-F261', '-Ilinep.mb261', '-MA', '-OM#zH')
      west, east, south, north = -78.70, -78.62, 28.48, 28.56
      result['mbclean'] = edits('mbclean', '--deviation-max=3.0')
      result['cube'] = edits('mbclean', '--cube-spacing=60', '--cube-flag=outlier', '--cube-flag-threshold=0.1')
      result['mbareaclean'] = edits('mbareaclean', '--bin-size=100', '--std-dev-filter=1.0/10',
                                    '--bounds=%.9f/%.9f/%f/%f' % (west + area[0], east + area[1], south, north))
      result['mbvoxelclean'] = edits('mbvoxelclean', '--voxel-size=30/3', '--occupy-threshold=4', '--flag-empty')
      results.append(result)
    for name, here in results[0].items():
      with self.subTest(name=name):
        there = results[1][name]
        self.assertGreater(len(here), 0)
        self.assertEqual(len(there), len(here))
        if isinstance(here, bytes):
          self.assertEqual(there, here)
        else:
          for row, other in zip(here, there):
            for value, value_other in zip(row, other):
              self.assertAlmostEqual(value_other, value, delta=1.0e-6 if name in ('filter', 'averages') else 0.01)

  def testSpeedCut(self):
    """BATHCUTSPEED uses the speed in the data, and the processed file keeps it."""
    speeds = dict(self.rows('mblist', '-F261', '-Iraw.mb261', '-OMS'))
    slow, fast = sorted(speeds.values())
    self.assertGreater(fast - slow, 0.05)
    shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'speed.mb261'))
    run('mbset', '-F261', '-Ispeed.mb261', '-PBATHCUTSPEED:0:%.3f' % (slow + 0.2 * (fast - slow)), cwd=self.dir)
    run('mbprocess', '-F261', '-Ispeed.mb261', '-P', cwd=self.dir)
    self.assertEqual(dict(self.rows('mblist', '-F261', '-Ispeedp.mb261', '-OMS')), speeds)
    good = self.rows('mblist', '-F261', '-Ispeedp.mb261', '-MA', '-OMSz')
    self.assertGreater(len(good), 1000)
    self.assertEqual({speed for _, speed, _ in good}, {slow})

  def processed(self, *parameters, fields='M#z'):
    """The good soundings of the test file after mbprocess with these parameters of mbset."""
    for name in 'case.mb261', 'case.mb261.par', 'casep.mb261':
      if os.path.exists(os.path.join(self.dir, name)):
        os.remove(os.path.join(self.dir, name))
    shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'case.mb261'))
    run('mbset', '-F261', '-Icase.mb261', *['-P' + parameter for parameter in parameters], cwd=self.dir)
    run('mbprocess', '-F261', '-Icase.mb261', '-P', cwd=self.dir)
    return self.rows('mblist', '-F261', '-Icasep.mb261', '-MA', '-O' + fields)

  def testStaticOffsets(self):
    """Offsets for each beam are applied, also if the table lists more beams than a ping has."""
    before = self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OM#z')
    for lines in 1600, 2000:
      with self.subTest(lines=lines):
        with open(os.path.join(self.dir, 'static.txt'), 'w') as f:
          f.writelines('%d %.3f\n' % (beam, 0.001 * beam) for beam in range(lines))
        after = self.processed('STATICFILE:static.txt')
        self.assertEqual([row[:2] for row in after], [row[:2] for row in before])
        for (_, beam, depth), (_, _, depth_before) in zip(after, before):
          self.assertAlmostEqual(depth_before - depth, 0.001 * beam, delta=0.002)

  def testModeBeforeFile(self):
    """A mode that is given before the file it needs is kept."""
    with open(os.path.join(self.dir, 'angle.txt'), 'w') as f:
      f.write('-90.0 2.0\n90.0 2.0\n')
    with open(os.path.join(self.dir, 'adjusted.txt'), 'w') as f:
      for time_d, longitude, latitude in self.rows('mblist', '-F261', '-Iraw.mb261', '-OMXY'):
        f.write('2021 05 02 00 00 0.0 %.6f %.9f %.9f 0 0 0 0 0 0 5.0\n' % (time_d, longitude, latitude))
    before = self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OM#z')
    for parameters, change in (('STATICMODE:2', 'STATICFILE:angle.txt'), -2.0), (('NAVADJMODE:1', 'NAVADJFILE:adjusted.txt'), 0.0):
      for order in parameters, parameters[::-1]:
        with self.subTest(order=order):
          after = self.processed(*order)
          self.assertEqual([row[:2] for row in after], [row[:2] for row in before])
          for row, row_before in zip(after, before):
            self.assertAlmostEqual(row[2] - row_before[2], change, delta=0.002)

  def testAmplitudeCuts(self):
    """Amplitudes inside a cut become zero, with a correction by angle too, and no sounding is flagged."""
    with open(os.path.join(self.dir, 'angle.aga'), 'w') as f:
      f.write('# table: 0\n# nangles: 3\n# time: 2021/05/02 00:13:36.000000 1619914416.000000\n'
              '-90.0 -30.0 1.0\n0.0 -10.0 1.0\n90.0 -30.0 1.0\n')
    uncorrected = None
    for correction in (), ('AMPCORRFILE:angle.aga', 'AMPCORRTYPE:0', 'AMPCORRANGLE:30.0'):
      before = self.processed('DRAFTOFFSET:0.0', *correction, fields='M#zDB')
      self.assertFalse(any(row[4] == 0.0 for row in before))
      self.assertNotEqual(before, uncorrected)
      uncorrected = before
      for cut, inside in (('AMPCUTNUMBER:100:300', lambda beam, across: 100 <= beam <= 300),
                          ('AMPCUTDISTANCE:-500.0:-200.0', lambda beam, across: -500.0 <= across <= -200.0)):
        with self.subTest(correction=correction, cut=cut):
          after = self.processed(*correction, cut, fields='M#zDB')
          self.assertEqual([row[:4] for row in after], [row[:4] for row in before])
          self.assertGreater(sum(inside(row[1], row[3]) for row in before), 100)
          for row, row_before in zip(after, before):
            self.assertAlmostEqual(row[4], 0.0 if inside(row[1], row[3]) else row_before[4], delta=0.001)

  def testCorrectionTableWithoutValues(self):
    """A correction table without any value, as mbbackangle writes it for pings without soundings, changes nothing."""
    before = self.processed('DRAFTOFFSET:0.0', fields='M#zB')
    for name, value in ('AMPCORRTYPE:0', 0.0), ('AMPCORRTYPE:1', 0.0), ('AMPCORRTYPE:0', 5.0):
      with open(os.path.join(self.dir, 'empty.aga'), 'w') as f:
        f.write('# table: 0\n# nangles: 3\n# time: 2021/05/02 00:13:36.000000 1619914416.000000\n'
                '-90.0 0.0 0.0\n0.0 %.1f 0.0\n90.0 0.0 0.0\n' % value)
      with self.subTest(name=name, value=value):
        self.assertEqual(self.processed('AMPCORRFILE:empty.aga', name, fields='M#zB'), before)

  def testFilesOfCorrectionTables(self):
    """Files of correction tables can be joined and can have empty lines, and a file that is not complete is not used."""
    run('mbbackangle', '-F261', '-Iraw.mb261', '-A1', '-P1', cwd=self.dir)
    with open(os.path.join(self.dir, 'raw.mb261.aga')) as f:
      tables = f.read()
    self.assertEqual(tables.count('# table:'), 2)
    earlier = re.sub(r'(# time:.* )([0-9.]+)', lambda m: '%s%.6f' % (m.group(1), float(m.group(2)) - 3600.0), tables)
    self.assertNotEqual(earlier, tables)

    def corrected(text):
      with open(os.path.join(self.dir, 'tables.aga'), 'w') as f:
        f.write(text)
      return self.processed('AMPCORRFILE:tables.aga', 'AMPCORRTYPE:0', fields='M#B')

    expected = corrected(tables)
    self.assertNotEqual(expected, self.processed('DRAFTOFFSET:0.0', fields='M#B'))
    for name, text in ('empty lines', tables.replace('#\n#\n', '\n\n')), ('joined', earlier + tables):
      with self.subTest(name=name):
        values = corrected(text)
        self.assertEqual([row[:2] for row in values], [row[:2] for row in expected])
        self.assertLess(max(abs(row[2] - other[2]) for row, other in zip(values, expected)), 0.01)
    for name, size in ('in the last table', len(tables) - 500), ('after the last header', tables.rindex('# nangles:') + 16):
      with self.subTest(cut=name):
        with self.assertRaisesRegex(AssertionError, 'Table 1 of correction file .* angles instead of 81'):
          corrected(tables[:size])

  def testMbsetCommands(self):
    """The limits of a cut can be given in all ways, and commands that are not right are reported and not used."""
    before = self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OM#z')
    for limits in '5:20', '5 20', '5/20':  # the ship ran at 14.9 and 15.0 km/h
      with self.subTest(limits=limits):
        self.assertEqual(self.processed('BATHCUTSPEED:' + limits), before)
    self.assertEqual(self.processed('BATHCUTSPEED:16 20'), [])
    for command in 'DRAFTOFSET:1.0', 'DRAFTS:1.0', 'BATHCUTSPEED:5', 'BATHCUTSPEED':
      with self.subTest(command=command):
        shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'wrong.mb261'))
        self.assertNotEqual(run('mbset', '-F261', '-Iwrong.mb261', '-P' + command, cwd=self.dir, check=False,
                                output='returncode'), 0)
        self.assertFalse(os.path.exists(os.path.join(self.dir, 'wrong.mb261.par')))

  def testTravelTimeFactor(self):
    """TTMULTIPLY changes the distances that are calculated from the travel times."""
    run('mbsvplist', '-F261', '-Iraw.mb261', '-O', cwd=self.dir)
    profile, = [name for name in os.listdir(self.dir) if name.startswith('raw') and name.endswith('.svp')]
    before = self.processed('SVPFILE:' + profile, fields='M#zc')
    after = self.processed('SVPFILE:' + profile, 'TTMULTIPLY:1.01', fields='M#zc')
    self.assertEqual([row[:2] for row in after], [row[:2] for row in before])
    for (_, _, depth_before, sonar_depth), (_, _, depth, _) in zip(before, after):
      self.assertAlmostEqual((depth - sonar_depth) / (depth_before - sonar_depth), 1.01, delta=0.001)

  def testParameterFile(self):
    """Lines of a parameter file that is not written by mbset are used or reported."""
    with open(os.path.join(self.dir, 'sonardepth.txt'), 'w') as f:
      f.write('1619914000.0 20.0\n1619915000.0 20.0\n')

    def processed(*lines):
      shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'hand.mb261'))
      with open(os.path.join(self.dir, 'hand.mb261.par'), 'w') as f:
        f.write(''.join(line + '\n' for line in ('FORMAT 261', 'OUTFILE handp.mb261') + lines))
      messages = run('mbprocess', '-F261', '-Ihand.mb261', '-P', cwd=self.dir, output='stderr')
      return self.rows('mblist', '-F261', '-Ihandp.mb261', '-MA', '-OM#zc'), 'Line not used' in messages

    before = self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OM#zc')
    for name in 'sensordepth', 'SENSORDEPTH', 'SONARDEPTH':
      with self.subTest(name=name):
        after, reported = processed(name + 'FILE sonardepth.txt', name + 'FORMAT 1')
        self.assertFalse(reported)
        for row, row_before in zip(after, before):
          self.assertAlmostEqual(row[3], 20.0, delta=0.002)
          self.assertAlmostEqual(row[2] - row[3], row_before[2] - row_before[3], delta=0.002)
    for lines in ('KLUGE002 0',), ('BATHCUTSPEED 10 20', ''):
      with self.subTest(lines=lines):
        self.assertEqual(processed(*lines), (before, False))
    self.assertNotEqual(processed('KLUGE002')[0], before)
    for line in 'BATHCUTSPEED 10', 'BATHCUTSPEED:10:20', 'TIDFILE sonardepth.txt':
      with self.subTest(line=line):
        self.assertEqual(processed(line), (before, True))
    # a misspelled name is not taken for a shorter one, here DRAFT and SVP, and a value has to follow the name
    self.assertNotEqual(processed('DRAFTMODE 1', 'DRAFTOFFSET 1.0')[0], before)
    for line in 'DRAFTOFSET 1.0', 'DRAFTOFFSET:1.0', 'DRAFTOFFSET', 'SVPFIL sonardepth.txt':
      with self.subTest(line=line):
        self.assertEqual(processed('DRAFTMODE 1', line), (before, True))

  def testInputListStays(self):
    """mbgrid and mbmosaic write the list of the files used as root.mb-1. With an input list of this name, or with such a list
    in the input list, they stop and leave the lists as they are."""
    lists = {'used.mb-1': 'raw.mb261 261\n', 'survey.mb-1': 'used.mb-1 -1\n', 'surveys.mb-1': 'survey.mb-1 -1\n'}
    programs = (('mbgrid', '--spacing=0.001/0.001/degrees!', '--algorithm=1', '--output-format=4'),
                ('mbmosaic', '--grid-spacing=0.001/0.001/degrees!', '--grid-format=4', '--data-type=4'))
    for name, content in lists.items():
      with open(os.path.join(self.dir, name), 'w') as f:
        f.write(content)
    for command in programs:
      for datalist, root in (('used.mb-1', 'used'), ('survey.mb-1', 'used'), ('survey.mb-1', 'survey'),
                             ('surveys.mb-1', 'survey'), ('surveys.mb-1', 'map')):
        with self.subTest(program=command[0], datalist=datalist, root=root):
          grid = os.path.join(self.dir, root + '.asc')
          if os.path.exists(grid):
            os.remove(grid)
          run(*command, '--input=' + datalist, '--output=' + root, cwd=self.dir, check=root == 'map')
          for name, content in lists.items():
            with open(os.path.join(self.dir, name)) as f:
              self.assertEqual(f.read(), content)
          self.assertEqual(os.path.exists(grid), root == 'map')

  def testUniformSoundSpeed(self):
    """Depths for a sound speed of 1500 m/s keep the travel time between sonar and seafloor and can be changed back."""
    run('mbsvplist', '-F261', '-Iraw.mb261', '-O', cwd=self.dir)
    profile, = [name for name in os.listdir(self.dir) if name.startswith('raw') and name.endswith('.svp')]
    with open(os.path.join(self.dir, profile)) as f:
      points = [[float(value) for value in line.split()] for line in f if not line.startswith('#')]

    def travel_time(top, bottom):
      seconds = 0.0
      for (depth, speed), (next_depth, next_speed) in zip(points, points[1:]):
        upper, lower = max(top, depth), min(bottom, next_depth)
        if upper < lower:
          first, middle, last = [speed + (next_speed - speed) * (z - depth) / (next_depth - depth)
                                 for z in (upper, 0.5 * (upper + lower), lower)]
          seconds += (lower - upper) * (1.0 / first + 4.0 / middle + 1.0 / last) / 6.0
      return seconds

    before = self.processed('SVPFILE:' + profile, fields='M#zc')
    uniform = self.processed('SVPFILE:' + profile, 'SOUNDSPEEDREF:0', fields='M#zc')
    self.assertEqual([row[:2] for row in uniform], [row[:2] for row in before])
    self.assertGreater(len(before), 3000)
    for (_, _, depth_before, sonar_depth), (_, _, depth, _) in list(zip(before, uniform))[::20]:
      self.assertAlmostEqual(depth, sonar_depth + 1500.0 * travel_time(sonar_depth, depth_before), delta=0.003)
    shutil.move(os.path.join(self.dir, 'casep.mb261'), os.path.join(self.dir, 'uniform.mb261'))
    run('mbset', '-F261', '-Iuniform.mb261', '-PSVPFILE:' + profile, '-PSVPMODE:2', '-PSOUNDSPEEDREF:1', cwd=self.dir)
    run('mbprocess', '-F261', '-Iuniform.mb261', '-P', cwd=self.dir)
    after = self.rows('mblist', '-F261', '-Iuniformp.mb261', '-MA', '-OM#zc')
    self.assertEqual([row[:2] for row in after], [row[:2] for row in before])
    for row, row_before in zip(after, before):
      self.assertAlmostEqual(row[2], row_before[2], delta=0.003)

  def testTideAndSoundSpeedProfile(self):
    """The tide lifts the sonar and the sea surface together, so the sonar stays at its depth in the sound speed profile."""
    run('mbsvplist', '-F261', '-Iraw.mb261', '-O', cwd=self.dir)
    profile, = [name for name in os.listdir(self.dir) if name.startswith('raw') and name.endswith('.svp')]
    with open(os.path.join(self.dir, 'tide.txt'), 'w') as f:
      f.writelines('%d 3.0\n' % seconds for seconds in range(1619910000, 1619920000, 600))
    for parameters in (('ANGLEMODE:0',), ('ANGLEMODE:1',), ('SOUNDSPEEDREF:0',),
                       ('SVPMODE:2', 'SOUNDSPEEDREF:0'), ('SVPMODE:2', 'SOUNDSPEEDREF:1')):
      with self.subTest(parameters=parameters):
        before = self.processed('SVPFILE:' + profile, *parameters, fields='M#zcD')
        after = self.processed('SVPFILE:' + profile, *parameters, 'TIDEFILE:tide.txt', 'TIDEFORMAT:1', fields='M#zcD')
        self.assertGreater(len(before), 3000)
        self.assertEqual([row[:2] for row in after], [row[:2] for row in before])
        for row, row_before in zip(after, before):
          self.assertAlmostEqual(row[2], row_before[2] - 3.0, delta=0.003)
          self.assertAlmostEqual(row[3], row_before[3] - 3.0, delta=0.003)
          self.assertAlmostEqual(row[4], row_before[4], delta=0.003)

  # corrections by the angle at the seafloor: 1 dB and 0.1 m for each degree
  LEVELS = '# table: 0\n# nangles: 3\n# time: 2021/05/02 00:13:36.000000 1619914416.000000\n' \
           '-90.0 -100.0 1.0\n0.0 -10.0 1.0\n90.0 -100.0 1.0\n'
  LEVEL_TABLES = ('AMPCORRFILE:levels.txt', 'AMPCORRTYPE:0', 'AMPCORRANGLE:30.0',
                  'SSCORRFILE:levels.txt', 'SSCORRTYPE:0', 'SSCORRANGLE:30.0')

  def writeDepthChanges(self):
    """Writes a tide of 3 m and a navigation that is adjusted by 3 m in depth."""
    with open(os.path.join(self.dir, 'tide.txt'), 'w') as f:
      f.write('1619910000 3.0\n1619920000 3.0\n')
    with open(os.path.join(self.dir, 'moved.txt'), 'w') as f:
      for time_d, longitude, latitude in self.rows('mblist', '-F261', '-Iraw.mb261', '-OMXY'):
        f.write('2021 05 02 00 00 0.0 %.6f %.9f %.9f 0 0 0 0 0 0 -3.0\n' % (time_d, longitude, latitude))

  def testDraftWithoutDepths(self):
    """KLUGE006 gives the sonar another draft and keeps the depths, but a tide and an adjusted navigation change both."""
    self.writeDepthChanges()
    for rotation in (), ('ROLLBIAS:1.0',):
      before = self.processed('DRAFTOFFSET:0.0', *rotation, fields='zc')
      for name, changes, change in (('draft', (), 0.0), ('tide', ('TIDEFILE:tide.txt', 'TIDEFORMAT:1'), -3.0),
                                    ('adjusted navigation', ('NAVADJMODE:2', 'NAVADJFILE:moved.txt'), -3.0)):
        with self.subTest(change=name, rotation=rotation):
          after = self.processed('KLUGE006:1', 'DRAFTOFFSET:4.0', *rotation, *changes, fields='zc')
          self.assertEqual(len(after), len(before))
          self.assertGreater(len(after), 3000)
          for (depth, sonar_depth), (depth_before, sonar_depth_before) in zip(after, before):
            self.assertAlmostEqual(depth - depth_before, change, delta=0.004)
            self.assertAlmostEqual(sonar_depth - sonar_depth_before, change + 4.0, delta=0.004)

  def writeCorrections(self):
    """Writes files of corrections by angle, a CTD cast, a tide and an adjusted navigation."""
    self.writeDepthChanges()
    with open(os.path.join(self.dir, 'levels.txt'), 'w') as f:
      f.write(self.LEVELS)
    with open(os.path.join(self.dir, 'angles.txt'), 'w') as f:
      f.write('-90.0 9.0\n0.0 0.0\n90.0 9.0\n')
    with open(os.path.join(self.dir, 'cast.txt'), 'w') as f:
      f.write('0 26 35\n50 25 36\n200 15 35.5\n1000 5 34.5\n6000 2 34.7\n')

  def levels(self, *parameters):
    """Height of the sonar above each sounding, amplitudes and sidescan of the test file after mbprocess."""
    soundings = self.processed(*parameters, fields='zcB')
    sidescan = [value for value, in self.rows('mblist', '-F261', '-Icasep.mb261', '-NA', '-Ob')]
    return [depth - sonar_depth for depth, sonar_depth, _ in soundings], [row[2] for row in soundings], sidescan

  def compareLevels(self, after, before, number=3000):
    """Heights, amplitudes and sidescan have to be the same, apart from rounding."""
    for name, values, others in zip(('height', 'amplitude', 'sidescan'), after, before):
      self.assertEqual(len(values), len(others), name)
      self.assertGreater(len(values), number, name)
      self.assertLess(max(abs(value - other) for value, other in zip(values, others)), 0.004, name)

  def testAnglesWithTide(self):
    """Tide, draft and adjusted navigation move the sonar with the soundings, so the angles stay the same, and with them the
    corrections by angle and the backscatter levels."""
    self.writeCorrections()
    run('mbsvplist', '-F261', '-Iraw.mb261', '-O', cwd=self.dir)
    profile, = [name for name in os.listdir(self.dir) if name.startswith('raw') and name.endswith('.svp')]
    tide = 'TIDEFILE:tide.txt', 'TIDEFORMAT:1'
    moved = 'NAVADJMODE:2', 'NAVADJFILE:moved.txt'
    slope = self.LEVEL_TABLES + ('AMPCORRSLOPE:1', 'SSCORRSLOPE:1')
    for name, corrections, changes in (
        ('table', self.LEVEL_TABLES + ('AMPCORRSLOPE:0', 'SSCORRSLOPE:0'), (tide,)),
        ('table with slope', slope, (tide, ('DRAFTOFFSET:-3.0',), moved)),
        ('table and profile', slope + ('SVPFILE:' + profile,), (tide,)),
        ('levels', ('BSLEVELMODE:1',), (tide,)),
        ('levels with a cast', ('BSLEVELMODE:1', 'BSLEVELABSORPTIONFILE:cast.txt'), (tide,)),
        ('levels with a new draft only', ('KLUGE006:1', 'BSLEVELMODE:1'), (tide, moved)),
        ('static offsets', ('STATICFILE:angles.txt', 'STATICMODE:2'), (tide,))):
      before = self.levels('DRAFTOFFSET:0.0', *corrections)
      depth = self.processed('DRAFTOFFSET:0.0', *corrections)[0][2]
      for change in changes:
        with self.subTest(corrections=name, change=change[0]):
          self.compareLevels(self.levels(*corrections, *change), before)
          self.assertAlmostEqual(self.processed(*corrections, *change)[0][2], depth - 3.0, delta=0.004)

  def testGridOfOtherTide(self):
    """A topography grid is used at the height of the soundings: tables and levels do not depend on its tide or vertical datum."""
    self.writeCorrections()
    tide = 'TIDEFILE:tide.txt', 'TIDEFORMAT:1'
    tables = {}
    for name, changes in ('low', ()), ('high', tide), ('datum', ('DRAFTOFFSET:-200.0',)):  # the last one lies above zero
      self.processed(*(changes or ('DRAFTOFFSET:0.0',)))
      with open(os.path.join(self.dir, 'line.mb-1'), 'w') as f:
        f.write('casep.mb261 261 1.0\n')
      run('mbgrid', '--input=line.mb-1', '--data-type=2', '--algorithm=1', '--spacing=0.0005/0.0005/degrees!',
          '--clip=5/2', '--output=' + name, cwd=self.dir)
      run('mbbackangle', '-F261', '-Iraw.mb261', '-A1', '-A2', '-Q', '-N87/86.0', '-T' + name + '.grd', cwd=self.dir)
      tables[name] = []
      for suffix in 'aga', 'sga':
        with open(os.path.join(self.dir, 'raw.mb261.' + suffix)) as f:
          tables[name] += [[float(value) for value in line.split()] for line in f if line.strip() and line[0] != '#']
    self.assertGreater(len([row for row in tables['low'] if row[2] > 0.0]), 100)
    first = self.rows('mblist', '-F261', '-Iraw.mb261', '-OM')[0][0]
    with open(os.path.join(self.dir, 'first.esf'), 'wb') as f:
      f.write(b''.join(struct.pack('>d2i', first, beam, 1) for beam in range(1600)))
    for grid in 'high', 'datum':
      with self.subTest(corrections='tables of mbbackangle', grid=grid):
        for row, other in zip(tables['low'], tables[grid]):
          for value, value2 in zip(row, other):
            self.assertAlmostEqual(value, value2, delta=0.01)
    for name, corrections in (('table', self.LEVEL_TABLES + ('AMPCORRSLOPE:3', 'SSCORRSLOPE:3')),
                              ('levels', ('BSLEVELMODE:1', 'BSLEVELSLOPE:3'))):
      before = self.levels('DRAFTOFFSET:0.0', *corrections, 'AMPSSCORRTOPOFILE:low.grd')
      for grid, changes in ('low', tide), ('high', ()), ('high', tide), ('datum', ()):
        with self.subTest(corrections=name, grid=grid, changes=changes[:1]):
          self.compareLevels(self.levels('DRAFTOFFSET:0.0', *corrections, 'AMPSSCORRTOPOFILE:%s.grd' % grid, *changes), before)
      with self.subTest(corrections=name, flagged='first ping'):  # its sidescan is corrected with the grid, too
        flagged, other = [self.levels(*corrections, 'AMPSSCORRTOPOFILE:%s.grd' % grid, 'EDITSAVEFILE:first.esf', 'EDITSAVEMODE:1')
                          for grid in ('low', 'datum')]
        self.assertLess(len(flagged[0]), 0.6 * len(before[0]))
        self.compareLevels(other, flagged, number=1000)

  def testSpeedOfRawPings(self):
    """The speed of a ping in a raw file is that of the motion sensor, also if its position is corrected in a step."""
    ping = 1619914420.8908
    for case in 'step', 'no velocities':
      with self.subTest(case=case):
        data = bytearray(self.data)
        speeds = []
        start = 0
        while start < len(data):
          size, kind = struct.unpack_from('<I4s', data, start)
          if kind == b'#SKM' and data[start + 22] == 1:  # the motion sensor that gives the position
            info, = struct.unpack_from('<H', data, start + 20)
            samples, length = struct.unpack_from('<2H', data, start + 26)
            for sample in range(start + 20 + info, start + 20 + info + samples * length, length):
              seconds, nanoseconds = struct.unpack_from('<2I', data, sample + 8)
              latitude, = struct.unpack_from('<d', data, sample + 20)
              time_d = seconds + 1.0e-9 * nanoseconds
              speeds.append((time_d, 3.6 * math.hypot(*struct.unpack_from('<2f', data, sample + 68))))
              if case == 'no velocities':
                struct.pack_into('<3f', data, sample + 68, 0.0, 0.0, 0.0)
              elif time_d > ping - 0.01:  # a step of 0.55 m before the last of the 100 samples per second before the ping
                struct.pack_into('<d', data, sample + 20, latitude + 5.0e-6)
          start += size
        with open(os.path.join(self.dir, 'speed.kmall'), 'wb') as f:
          f.write(data)
        time1, speed1 = max(row for row in speeds if row[0] <= ping)
        time2, speed2 = min(row for row in speeds if row[0] > ping)
        right = speed1 + (speed2 - speed1) * (ping - time1) / (time2 - time1)
        time_d, speed = self.rows('mblist', '-F261', '-Ispeed.kmall', '-OMS')[1]
        self.assertAlmostEqual(time_d, ping, delta=0.001)
        self.assertAlmostEqual(right, 14.9, delta=0.1)
        self.assertAlmostEqual(speed, right, delta=0.005 if case == 'step' else 0.1)

  def testMissingSpeed(self):
    """If position records hold no speed (-1 or 65535), the speed of a ping comes from the positions."""
    ping = 1619914420.8908
    for missing, step in (-1.0, 1), (65535.0, 1), (-1.0, 2):  # in all records, or in every other one
      with self.subTest(missing=missing, step=step):
        data = bytearray()
        start = 0
        records = {b'#SPO': 0, b'#CPO': 0}
        while start < len(self.data):
          size, kind = struct.unpack_from('<I4s', self.data, start)
          datagram = bytearray(self.data[start:start + size])
          if kind in records:
            if records[kind] % step == 0:
              struct.pack_into('<f', datagram, 20 + struct.unpack_from('<H', datagram, 20)[0] + 28, missing)
            records[kind] += 1
          if kind != b'#SKM':  # without the motion sensor, which also gives positions and speeds
            data += datagram
          start += size
        with open(os.path.join(self.dir, 'missing.kmall'), 'wb') as f:
          f.write(data)
        run('mbpreprocess', '--input=missing.kmall', '--format=261', '--nav-async=12', cwd=self.dir)
        for name in 'missing.kmall', 'missing.mb261':
          time_d, speed = self.rows('mblist', '-F261', '-I' + name, '-OMS')[1]
          self.assertAlmostEqual(time_d, ping, delta=0.001)
          self.assertAlmostEqual(speed, 14.8, delta=0.3)

  def testShipAtRest(self):
    """If the ship stands still in the navigation file of the user, the logged speed of a ping is not used."""
    with open(os.path.join(self.dir, 'rest.kmall'), 'wb') as f:
      f.write(self.data)
    times = [row[0] for row in self.rows('mblist', '-F261', '-Irest.kmall', '-OM')]
    with open(os.path.join(self.dir, 'rest.txt'), 'w') as f:
      for i in range(int(times[-1] - times[0]) + 20):
        f.write('%.1f -70.0 40.0 0.0\n' % (times[0] - 10.0 + i))
    run('mbpreprocess', '--input=rest.kmall', '--format=261', '--nav-file=rest.txt', '--nav-file-format=1', cwd=self.dir)
    with open(os.path.join(self.dir, 'rest.mb261'), 'rb') as f:
      data = f.read()
    speeds = []
    start = 0
    while start < len(data):
      size, kind = struct.unpack_from('<I4s', data, start)
      if kind == b'#XMT':  # the values that mbpreprocess stored
        speeds.append(struct.unpack_from('<f', data, start + 24 + struct.unpack_from('<H', data, start + 24)[0] + 40)[0])
      start += size
    self.assertGreaterEqual(len(speeds), len(times))
    self.assertEqual(max(speeds), 0.0)

  def testPositionsOfTheSystemInUse(self):
    """mbnavlist lists the positions of the position system that the sonar uses, each with the time that the sonar uses."""
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261',
                           '0367_20240503_073513_EX2401_MB.snipped.kmall'), 'rb') as f:
      data = bytearray(f.read())  # an EM304 with three position systems
    for case in 'time of the sensor', 'time of the datagram':
      with self.subTest(case=case):
        positions = []
        systems = set()
        start = 0
        while start < len(data):
          size, kind = struct.unpack_from('<I4s', data, start)
          if kind == b'#SPO':
            datagram_time = struct.unpack_from('<2I', data, start + 12)
            length, system, status = struct.unpack_from('<3H', data, start + 20)
            seconds, nanoseconds, _, latitude, longitude = struct.unpack_from('<2If2d', data, start + 20 + length)
            systems.add(system)
            if case == 'time of the datagram':
              struct.pack_into('<H', data, start + 24, status & ~0x200)
              seconds, nanoseconds = datagram_time
            if status & 0x1:
              positions.append((seconds + 1.0e-9 * nanoseconds, longitude, latitude))
          start += size
        self.assertEqual(systems, {0, 1, 2})
        with open(os.path.join(self.dir, 'positions.kmall'), 'wb') as f:
          f.write(data)
        listed = self.rows('mbnavlist', '-F261', '-Ipositions.kmall', '-K12', '-OMXY')
        self.assertEqual(len(listed), len(positions))
        for values, expected in zip(listed, positions):
          self.assertAlmostEqual(values[0], expected[0], delta=1.0e-5)
          self.assertAlmostEqual(values[1], expected[1], delta=1.0e-8)
          self.assertAlmostEqual(values[2], expected[2], delta=1.0e-8)

  def testOutdatedFbtFile(self):
    """mbgrid reads a .fbt file in place of the data only if it is not older than the data."""
    with open(os.path.join(self.dir, 'tide.txt'), 'w') as f:
      f.write('1400000000 -10.0\n1900000000 -10.0\n')
    depths = [row[2] for row in self.rows('mblist', '-F261', '-Iraw.mb261', '-MA', '-OM#z')]
    deeper = [row[2] for row in self.processed('TIDEFILE:tide.txt', 'TIDEFORMAT:1')]
    self.assertAlmostEqual(sum(deeper) / len(deeper) - sum(depths) / len(depths), 10.0, delta=0.01)
    positions = self.rows('mblist', '-F261', '-Iraw.mb261', '-OXY')
    lon, lat = positions[0]
    with open(os.path.join(self.dir, 'line.mb-1'), 'w') as f:
      f.write('casep.mb261 261 1.0\n')

    def grid():
      run('mbgrid', '--input=line.mb-1', '--algorithm=1', '--output-format=4', '--spacing=0.001/0.001/degrees!',
          '--bounds=%.6f/%.6f/%.6f/%.6f' % (lon - 0.05, lon + 0.05, lat - 0.05, lat + 0.05), '--output=grid', cwd=self.dir)
      with open(os.path.join(self.dir, 'grid.asc')) as f:
        values = [float(v) for line in f if not line[0].isalpha() for v in line.split()]
      values = [v for v in values if 100.0 < v < 10000.0]
      self.assertGreater(len(values), 30)
      return sum(values) / len(values)

    data = os.path.join(self.dir, 'casep.mb261')
    right = grid()
    # the .fbt file of the data before the tide: used if it is as new as the data, not used if it is older
    shutil.copy(os.path.join(self.dir, 'raw.mb261.fbt'), data + '.fbt')
    for age, difference in (0, -10.0), (10, 0.0):
      with self.subTest(age=age):
        times = os.stat(data).st_mtime - age
        os.utime(data + '.fbt', (times, times))
        self.assertAlmostEqual(grid() - right, difference, delta=0.05)


if __name__ == '__main__':
  unittest.main()
