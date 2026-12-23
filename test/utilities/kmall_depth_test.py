#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of the values stored with each swath of KMALL (format 261) data by mbpreprocess and
mbprocess.

The data are two dual swath pings of an EM304 on NOAA Ship Okeanos Explorer (cruise
EX2101, public domain): whole datagrams copied unchanged from the original file. The two
swaths of a ping have their own time, position, heading, speed, sonar depth and attitude,
which mblist lists only for the first one, so the tests read them from the #MRZ and #XMT
datagrams of the format 261 files.
"""

import lzma
import math
import os
import shutil
import statistics
import struct
import subprocess
import tempfile
import unittest

KMALL = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261', 'EX2101_0351_cut.kmall.xz')


def datagrams(path):
  """Type and bytes of each datagram of a KMALL or format 261 file."""
  with open(path, 'rb') as f:
    data = f.read()
  i = 0
  while i < len(data):
    size = struct.unpack_from('<I', data, i)[0]
    yield data[i + 4:i + 8].decode(), data[i:i + size]
    i += size


def read_swaths(path):
  """The values of each swath, by ping counter and receiver fan: those of the ping, and under
  'soundings' the depth, acrosstrack and alongtrack distance of each beam with a detection, under
  'no detection' the distances of the others. For each beam also the travel time, the transmit
  delay of its sector and the alongtrack offset made from it."""
  swaths = {}
  for kind, d in datagrams(path):
    if kind not in ('#MRZ', '#XMT'):
      continue
    common, ping = struct.unpack_from('<HH', d, 24)
    v = swaths.setdefault((ping, d[29]), {})
    v['time ' + kind] = struct.unpack_from('<II', d, 12)
    k = 24 + common
    if kind == '#XMT':
      for name, form, offset in (('longitude', 'd', 8), ('latitude', 'd', 16), ('sensordepth', 'd', 24), ('heading', 'd', 32),
                                 ('speed', 'f', 40), ('roll', 'f', 44), ('pitch', 'f', 48), ('heave', 'f', 52)):
        v[name] = struct.unpack_from('<' + form, d, k + offset)[0]
      v['lever arm'] = struct.unpack_from('<ff', d, k + 60)
      size, sounding_size = struct.unpack_from('<HH', d, k)
      v['times'], v['offsets'] = zip(*[struct.unpack_from('<4xf12xf', d, k + size + i * sounding_size)
                                       for i in range(struct.unpack_from('<i', d, k + 56)[0])])
      continue
    size, nsectors, sector_size = struct.unpack_from('<H', d, k)[0], *struct.unpack_from('<HH', d, k + 92)
    v['heading #MRZ'], v['sonar depth #MRZ'] = struct.unpack_from('<f', d, k + 96)[0], struct.unpack_from('<f', d, k + 104)[0]
    v['latitude #MRZ'], v['longitude #MRZ'] = struct.unpack_from('<dd', d, k + 124)
    delays = [struct.unpack_from('<f', d, k + size + i * sector_size + 4)[0] for i in range(nsectors)]
    k += size + nsectors * sector_size
    size, nmain, _, sounding_size = struct.unpack_from('<HHHH', d, k)
    nextra, nclasses, class_size = struct.unpack_from('<HHH', d, k + 26)
    k += size + nclasses * class_size
    v['delays'] = [delays[d[k + i * sounding_size + 2]] for i in range(nmain + nextra)]
    v['soundings'], v['no detection'] = {}, []
    for i in range(nmain + nextra):
      s = k + i * sounding_size
      if d[s + 11] != 1:  # beam flag: 1 is a beam without a detection
        v['soundings'][i] = struct.unpack_from('<fff', d, s + 96)
      else:
        v['no detection'].append(struct.unpack_from('<ff', d, s + 100))
  return swaths


class KmallDepthTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    cls.tmp = tempfile.TemporaryDirectory()
    with lzma.open(KMALL) as f, open(os.path.join(cls.tmp.name, 'line.kmall'), 'wb') as g:
      g.write(f.read())
    cls.run_program('mbpreprocess', '--input=line.kmall', '--format=261')
    cls.swaths = read_swaths(os.path.join(cls.tmp.name, 'line.mb261'))

  @classmethod
  def tearDownClass(cls):
    cls.tmp.cleanup()

  @classmethod
  def run_program(cls, name, *args):
    return subprocess.run([os.path.abspath('../../src/utilities/' + name)] + list(args), cwd=cls.tmp.name,
                          check=True, capture_output=True, text=True).stdout

  def process(self, name, *parameters):
    """The swaths of file name processed by mbprocess, and the name of the output file."""
    self.run_program('mbset', '-F261', '-I', name, *['-P' + p for p in parameters])
    self.run_program('mbprocess', '-F261', '-I', name)
    output = name.replace('.mb261', 'p.mb261')
    return read_swaths(os.path.join(self.tmp.name, output)), output

  def testData(self):
    """The data show the faults tested here: the ship heaves, and the swaths of the second ping differ."""
    self.assertEqual(sorted(self.swaths), [(507, 0), (507, 1), (508, 0), (508, 1)])
    self.assertGreater(min(abs(v['heave']) for v in self.swaths.values()), 0.08)
    for value in ('longitude', 'sensordepth', 'heading', 'speed', 'roll', 'pitch', 'heave'):
      self.assertNotEqual(self.swaths[(508, 0)][value], self.swaths[(508, 1)][value], value)

  def testSpeed(self):
    """mbpreprocess stores the speed over ground in m/s and with it the way of the ship from the time of
    the ping to the pulse of each transmit sector: both were 3.6 times too large. (Roll and pitch move
    the arrays by up to 0.03 m more.) Only the beams of the second ping whose echoes came back within 2 s
    have motion data: the others are made from the soundings of the sonar, in which this way is contained."""
    position_data = [d for kind, d in datagrams(os.path.join(self.tmp.name, 'line.kmall')) if kind == '#SPO']
    speed = statistics.median(struct.unpack_from('<f', d, 20 + struct.unpack_from('<H', d, 20)[0] + 28)[0] for d in position_data)
    self.assertAlmostEqual(speed, 4.15, delta=0.05)
    for key, v in self.swaths.items():
      with self.subTest(ping=key[0], swath=key[1]):
        self.assertAlmostEqual(v['speed'], speed, delta=0.1)
        self.assertEqual(len(v['offsets']), len(v['delays']))
        beams = list(zip(v['offsets'], v['delays'], v['times']))
        self.assertGreater(max(delay for _, delay, time in beams if delay + time < 2.0), 0.06)
        for offset, delay, time in beams:
          if key[0] == 507 or delay + time > 2.2:
            self.assertEqual(offset, 0.0)
          elif delay + time < 2.0:
            self.assertAlmostEqual(offset, delay * speed, delta=0.05)
    for listed in self.run_program('mblist', '-F261', '-I', 'line.mb261', '-OS').split():
      self.assertAlmostEqual(float(listed), 3.6 * speed, delta=0.4)  # km/h

  def testDepthSensor(self):
    """The depth of an underwater vehicle is measured at its depth sensor, and the DPHI line of the installation text
    gives the place of this sensor. The sonar depth needs the lever arm from there to the transmit array, turned with
    roll and pitch. (Here the line is added to the data of the ship, and the depth of the sensor comes from a file.)"""
    seconds = [v['time #MRZ'][0] for v in self.swaths.values()]
    with open(os.path.join(self.tmp.name, 'depth.txt'), 'w') as f:
      # a value every 0.1 s: with values far apart the second swath of a ping keeps the change that the sonar logged
      for i in range(10 * (min(seconds) - 1), 10 * (max(seconds) + 2)):
        f.write('%.1f 50.0\n' % (i / 10))
    swaths = []
    for name, sensor in (('without.kmall', b'DPHI:U=NOT_SET'), ('with.kmall', b'DPHI:X=-10.000;Y=2.000;Z=3.000;D=0.000;U=ACTIVE')):
      with open(os.path.join(self.tmp.name, name), 'wb') as f:
        for kind, d in datagrams(os.path.join(self.tmp.name, 'line.kmall')):
          if kind == '#IIP':
            self.assertIn(b'DPHI:U=NOT_SET', d)
            self.assertIn(b'TRAI_TX1:N=0;X=6.167;Y=1.814;Z=6.797;', d)
            body = d[22:-4].replace(b'DPHI:U=NOT_SET', sensor)
            size = struct.pack('<I', 22 + len(body) + 4)
            d = size + d[4:20] + struct.pack('<H', len(body) + 2) + body + size
          f.write(d)
      self.run_program('mbpreprocess', '--input=' + name, '--format=261', '--sensordepth-file=depth.txt',
                       '--sensordepth-file-format=1')
      swaths.append(read_swaths(os.path.join(self.tmp.name, name.replace('.kmall', '.mb261'))))
    for key, v in swaths[1].items():
      with self.subTest(ping=key[0], swath=key[1]):
        roll, pitch = math.radians(v['roll']), math.radians(v['pitch'])
        lever = ((6.797 - 3.0) * math.cos(roll) * math.cos(pitch) + (1.814 - 2.0) * math.sin(roll) * math.cos(pitch) -
                 (6.167 + 10.0) * math.sin(pitch))
        for value in ('sensordepth', 'sonar depth #MRZ'):
          self.assertAlmostEqual(v[value] - swaths[0][key][value], lever, delta=0.001)

  def testNothingChanged(self):
    """mbprocess without a correction leaves every value of both swaths as it is, once and again:
    each run took the heave from the sonar depth and gave the second swath the values of the first."""
    name = 'line.mb261'
    for run in range(1, 4):
      swaths, name = self.process(name, 'DRAFTMODE:1', 'DRAFTOFFSET:0.0')
      self.assertEqual(sorted(swaths), sorted(self.swaths))
      for key, before in self.swaths.items():
        with self.subTest(run=run, ping=key[0], swath=key[1]):
          after = swaths[key]
          for value in before:
            if value not in ('soundings', 'no detection'):
              self.assertEqual(after[value], before[value], value)
          # beams without a detection have no distance from the sonar
          self.assertEqual(set(after['no detection']), {after['lever arm']})
          self.assertEqual(sorted(after['soundings']), sorted(before['soundings']))
          for beam, sounding in before['soundings'].items():
            for new, old in zip(after['soundings'][beam], sounding):
              self.assertAlmostEqual(new, old, delta=0.001)

  def testCorrections(self):
    """A sonar depth, heading and position correction changes both swaths by its amount, and nothing else."""
    shutil.copy(os.path.join(self.tmp.name, 'line.mb261'), os.path.join(self.tmp.name, 'corrected.mb261'))
    swaths, _ = self.process('corrected.mb261', 'DRAFTMODE:1', 'DRAFTOFFSET:2.0', 'HEADINGMODE:2', 'HEADINGOFFSET:10.0',
                             'NAVSHIFTX:100.0', 'NAVSHIFTY:-50.0')
    self.assertEqual(sorted(swaths), sorted(self.swaths))
    metres = math.radians(1.0) * 6371000.0
    for key, before in self.swaths.items():
      with self.subTest(ping=key[0], swath=key[1]):
        after = swaths[key]
        for value in ('sensordepth', 'sonar depth #MRZ'):
          self.assertAlmostEqual(after[value] - before[value], 2.0, places=5)
        for value in ('heading', 'heading #MRZ'):
          self.assertAlmostEqual(after[value] - before[value], 10.0, places=4)
        east = (after['longitude'] - before['longitude']) * metres * math.cos(math.radians(before['latitude']))
        north = (after['latitude'] - before['latitude']) * metres
        self.assertAlmostEqual(east, 100.0, delta=1.0)  # the metre conversion here is that of a sphere
        self.assertAlmostEqual(north, -50.0, delta=0.5)
        for value in ('time #MRZ', 'time #XMT', 'speed', 'roll', 'pitch', 'heave'):
          self.assertEqual(after[value], before[value], value)
        for beam, sounding in before['soundings'].items():
          depth, across, along = (new - old for new, old in zip(after['soundings'][beam], sounding))
          self.assertAlmostEqual(depth, 2.0, delta=0.001)
          self.assertLess(math.hypot(across, along), 0.1)  # the way between the swaths turns with the heading
    # the second swath stays where it was beside the first
    for value, places in (('longitude', 9), ('latitude', 9), ('heading', 4), ('sensordepth', 5)):
      self.assertAlmostEqual(swaths[(508, 1)][value] - swaths[(508, 0)][value],
                             self.swaths[(508, 1)][value] - self.swaths[(508, 0)][value], places=places)


if __name__ == '__main__':
  unittest.main()
