#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbsvplist command line app."""

import datetime
import lzma
import os
import shutil
import struct
import subprocess
import tempfile
import unittest


class MbsvplistTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbsvplist'

  def testNoArgs(self):
    cmd = [self.cmd]
    raised = False
    try:
      subprocess.check_output(cmd, stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(2, e.returncode)
      self.assertIn(b'Unable to open data list file:', e.output)
      self.assertIn(b'datalist.mb-1', e.output)
    self.assertTrue(raised)

  def testHelp(self):
    cmd = [self.cmd, '-h']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('lists all water sound velocity', output)
    self.assertIn('usage:', output)
    self.assertIn('-Nmin_num_pairs', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('lists all water sound velocity', output)
    self.assertIn('usage:', output)
    self.assertIn('-Nmin_num_pairs', output)
    self.assertIn('dbg2', output)
    self.assertIn('lonflip', output)
    self.assertIn('ssv_bounds_set:', output)


class MbsvplistKmallTest(unittest.TestCase):
  """Sound velocity profiles (#SVP datagrams) of a real EM304 file with two pings and one profile."""

  def setUp(self):
    self.cmd = os.path.abspath('../../src/utilities/mbsvplist')
    self.testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    tmpdir = tempfile.TemporaryDirectory()
    self.addCleanup(tmpdir.cleanup)
    self.dir = tmpdir.name
    with lzma.open(os.path.join(self.testdata, 'mb261', 'EX2101_0351_cut.kmall.xz')) as f:
      self.data = f.read()
    self.start = self.data.index(b'#SVP') - 4
    self.size, = struct.unpack_from('<I', self.data, self.start)
    self.time, = struct.unpack_from('<I', self.data, self.start + 12)
    common, points = struct.unpack_from('<HH', self.data, self.start + 20)
    first = self.start + 20 + common
    self.points = [struct.unpack_from('<2fI2f', self.data, first + 20 * i) for i in range(points)]
    self.head = self.data[self.start:first]

  def svp(self, points, time=0):
    # the #SVP datagram of the file with other points and another time (seconds later)
    head = bytearray(self.head)
    size = len(head) + 20 * len(points) + 4
    struct.pack_into('<I', head, 0, size)
    struct.pack_into('<I', head, 12, self.time + time)
    struct.pack_into('<H', head, 22, len(points))
    return bytes(head) + b''.join(struct.pack('<2fI2f', *point) for point in points) + struct.pack('<I', size)

  def write(self, name, *svps):
    # the file with these datagrams instead of its own #SVP datagram
    with open(os.path.join(self.dir, name), 'wb') as f:
      f.write(self.data[:self.start] + b''.join(svps) + self.data[self.start + self.size:])

  def svplist(self, *args):
    return subprocess.run([self.cmd] + list(args), cwd=self.dir, check=True, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE).stdout.decode()

  def heads(self, *args):
    # date, time, longitude and latitude of the profiles
    return [line.split()[2:] for line in self.svplist(*args).splitlines() if line.startswith('## MB-SVP')]

  def pings(self, name, iformat):
    output = subprocess.check_output([os.path.join(os.path.dirname(self.cmd), 'mblist'), '-F%d' % iformat, '-I' + name,
                                      '-OtXY'], cwd=self.dir, stderr=subprocess.DEVNULL).decode()
    return [line.split() for line in output.splitlines()]

  def slower(self, first):
    # the profile of the file, 10 m/s slower from a point on
    return [point if i < first else (point[0], point[1] - 10.0) + point[2:] for i, point in enumerate(self.points)]

  def testTimeAndPosition(self):
    # Each profile has the time of its datagram and the position of the last ping before it. The pings are at
    # 00:13:36 and 00:13:40.
    datagrams = [self.svp(self.points), self.svp(self.slower(0)), self.svp(self.slower(1))]
    times = (1619914410, 1619914418, 1619914425)
    datagrams = [d[:12] + struct.pack('<2I', time, 500000000) + d[20:] for d, time in zip(datagrams, times)]
    self.write('a.kmall', *datagrams)
    heads = self.heads('-F261', '-Ia.kmall')
    self.assertEqual(['00:13:30.500000', '00:13:38.500000', '00:13:45.500000'], [head[1] for head in heads])
    self.assertEqual(['2021/05/02'] * 3, [head[0] for head in heads])
    pings = self.pings('a.kmall', 261)
    self.assertEqual(2, len(pings))
    self.assertNotEqual(pings[0][6:], pings[1][6:])
    for head, ping in zip(heads, (pings[0], pings[0], pings[1])):
      self.assertAlmostEqual(float(ping[6]), float(head[2]), places=8)
      self.assertAlmostEqual(float(ping[7]), float(head[3]), places=8)

  def testDifferentProfiles(self):
    # A profile that differs in its last point only is another profile. Four profiles: a, b, a, a.
    last = self.slower(len(self.points) - 1)
    self.write('a.kmall', self.svp(self.points), self.svp(last, 1), self.svp(self.points, 2), self.svp(self.points, 3))
    self.assertEqual('2', self.svplist('-F261', '-Ia.kmall', '-C').strip())
    # each change, each different profile, all
    self.assertEqual(3, len(self.heads('-F261', '-Ia.kmall')))
    self.assertEqual(2, len(self.heads('-F261', '-Ia.kmall', '-M1')))
    self.assertEqual(4, len(self.heads('-F261', '-Ia.kmall', '-M2')))
    table = self.svplist('-F261', '-Ia.kmall', '-T').splitlines()
    self.assertEqual(3, len([line for line in table if not line.startswith('#')]))
    # the number in the name of a file is that of the profile in the swath file
    self.svplist('-F261', '-Ia.kmall', '-O')
    self.assertEqual(['a.kmall_000.svp', 'a.kmall_001.svp', 'a.kmall_002.svp'],
                     sorted(name for name in os.listdir(self.dir) if name.endswith('.svp')))

  def testManyPoints(self):
    # kmall profiles can have up to 2000 points.
    step = (self.points[-1][0] - self.points[0][0]) / 1999
    points = [(self.points[0][0] + step * i, 1500.0 + 0.01 * i, 0, 0.0, 0.0) for i in range(2000)]
    self.write('a.kmall', self.svp(points))
    self.svplist('-F261', '-Ia.kmall', '-O')
    with open(os.path.join(self.dir, 'a.kmall_000.svp')) as f:
      lines = f.read().splitlines()
    self.assertIn('## Number of SVP Points: 2000', lines)
    values = [[float(value) for value in line.split()] for line in lines if not line.startswith('#')]
    self.assertEqual(2000, len(values))
    for value, point in zip(values, points):
      self.assertAlmostEqual(point[0], value[0], delta=0.006)
      self.assertAlmostEqual(point[1], value[1], delta=0.006)

  def testZeroDepth(self):
    # -Z sets the first depth to zero and says so.
    self.write('a.kmall', self.svp([(0.5,) + self.points[0][1:]] + self.points[1:]))
    comment = '## Initial depth reset from 0.500000 to 0.0 meters'
    output = self.svplist('-F261', '-Ia.kmall')
    self.assertNotIn(comment, output)
    self.assertRegex(output, r'\n +0\.50\t')
    output = self.svplist('-F261', '-Ia.kmall', '-Z')
    self.assertIn(comment, output)
    self.assertRegex(output, r'\n +0\.00\t')

  def testDatalist(self):
    # The first profile of a file gets the time and position of the first ping of this file, not those of the
    # last ping of the file before it.
    name = '0008_20111219_210356_METEOR_EM122.snipped.all'
    shutil.copyfile(os.path.join(self.testdata, 'mb58', name), os.path.join(self.dir, name))
    self.write('a.kmall', self.svp(self.points))
    self.write('b.kmall', self.svp(self.points), self.svp(self.slower(5), 1))
    with open(os.path.join(self.dir, 'list.mb-1'), 'w') as f:
      f.write('a.kmall 261\n%s 58\nb.kmall 261\n' % name)
    heads = self.heads('-F-1', '-Ilist.mb-1')
    self.assertEqual(4, len(heads))
    ping = self.pings(name, 58)[0]
    self.assertEqual('/'.join(ping[:3]) + ' ' + ':'.join(ping[3:6]), ' '.join(heads[1][:2]))
    self.assertAlmostEqual(float(ping[6]), float(heads[1][2]), places=8)
    self.assertAlmostEqual(float(ping[7]), float(heads[1][3]), places=8)
    # each different profile of all files once
    self.assertEqual(3, len(self.heads('-F-1', '-Ilist.mb-1', '-M1')))

  def testProfileToProcess(self):
    # -P sets the first profile of each file, also with -M1 if the file before it has the same one
    self.write('a.kmall', self.svp(self.points), self.svp(self.slower(len(self.points) // 2), 1))
    self.write('b.kmall', self.svp(self.points))
    with open(os.path.join(self.dir, 'list.mb-1'), 'w') as f:
      f.write('a.kmall 261\nb.kmall 261\n')
    for mode in '-M0', '-M1', '-M2':
      with self.subTest(mode=mode):
        self.svplist('-F-1', '-Ilist.mb-1', mode, '-P')
        for name in 'a.kmall', 'b.kmall':
          with open(os.path.join(self.dir, name + '.par')) as f:
            self.assertIn('SVPFILE ' + name + '_000.svp\n', f.read())
          os.remove(os.path.join(self.dir, name + '.par'))

  def testSeveralProfiles(self):
    # mbprocess uses one profile for a whole file: -P warns of another one that really differs, with its time. One point
    # with another speed near the sonar, as from its sound speed probe, hardly changes the depths.
    probe = [point if i != 1 else (point[0], point[1] - 5.0) + point[2:] for i, point in enumerate(self.points)]
    for name, svps, warned in (('same.kmall', [self.points, self.points], False), ('probe.kmall', [self.points, probe], False),
                               ('other.kmall', [self.points, probe, self.slower(0)], True)):
      with self.subTest(name=name):
        # both pings follow the profiles
        self.write(name, *[self.svp(points, i - 10) for i, points in enumerate(svps)])
        messages = subprocess.run([self.cmd, '-F261', '-I' + name, '-P'], cwd=self.dir, check=True, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE).stderr.decode()
        self.assertEqual(warned, 'Warning: %s has different sound speed profiles' % name in messages, messages)
        if warned:
          time = datetime.datetime.fromtimestamp(self.time - 8, datetime.timezone.utc)
          self.assertIn('from %s on' % time.strftime('%Y/%m/%d %H:%M:%S'), messages)
          self.assertIn('divide the file after the\nfirst ping that follows this time', messages)
    # The sonar can still have used the old profile for the first ping after a new one. So there is no warning if only this
    # ping follows, as in the first part of a file that was divided behind it, and none for a profile that came after the
    # last ping. The pings are at 00:13:36 and 00:13:40.
    for name, time in ('last.kmall', 1619914418), ('later.kmall', 1619914421):
      with self.subTest(name=name):
        self.write(name, self.svp(self.points), self.svp(self.slower(0), time - self.time))
        messages = subprocess.run([self.cmd, '-F261', '-I' + name, '-P'], cwd=self.dir, check=True, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE).stderr.decode()
        self.assertNotIn('different sound speed profiles', messages)


class MbsvplistKongsbergTest(unittest.TestCase):
  """Real data of the older Kongsberg formats. The sonar formed the beams with the sound speed measured at the sonar."""

  def setUp(self):
    self.bin = os.path.abspath('../../src/utilities')
    self.testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    tmp = tempfile.TemporaryDirectory()
    self.addCleanup(tmp.cleanup)
    self.dir = tmp.name

  def run_program(self, *args):
    return subprocess.run([os.path.join(self.bin, args[0])] + list(args[1:]), cwd=self.dir, check=True,
                          capture_output=True, text=True).stdout

  def soundings(self, name):
    return [[float(value) for value in line.split()] for line in
            self.run_program('mblist', '-F57', '-I', name, '-MA', '-O#zD').splitlines()]

  def testRecalculatedDepths(self):
    """One EM120 ping of RV Nathaniel B. Palmer (cruise NBP1403), 2900 m deep. The sound speed measured at the sonar is
    6.6 m/s above that of the profile."""
    with open(os.path.join(self.testdata, 'mb56', 'nbp1403-filtered-em120.mb56'), 'rb') as f:
      data = f.read()
    end = 0  # the file has three pings, each with its own profile and installation datagram: keep the first one
    while end == 0 or data[end + 5:end + 6] != b'I':
      end += 4 + struct.unpack_from('<I', data, end)[0]
    with open(os.path.join(self.dir, 'line.mb56'), 'wb') as f:
      f.write(data[:end])
    self.run_program('mbpreprocess', '--input=line.mb56', '--format=56')
    self.run_program('mbsvplist', '-F57', '-Iline.mb57', '-P')
    self.run_program('mbprocess', '-F57', '-Iline.mb57')
    before, after = self.soundings('line.mb57'), self.soundings('linep.mb57')
    self.assertGreater(len(before), 180)
    self.assertEqual([row[0] for row in after], [row[0] for row in before])
    outer = [new[1] - old[1] for old, new in zip(before, after) if abs(old[2]) > old[1]]
    self.assertGreater(len(outer), 50)
    self.assertLess(max(abs(difference) for difference in outer), 3.0)
    self.assertLess(abs(sum(outer)) / len(outer), 1.0)

  def testAngleMode(self):
    shutil.copyfile(os.path.join(self.testdata, 'mb58', '0008_20111219_210356_METEOR_EM122.snipped.all'),
                    os.path.join(self.dir, 'line.mb58'))
    self.run_program('mbsvplist', '-F58', '-Iline.mb58', '-P')
    with open(os.path.join(self.dir, 'line.mb58.par')) as f:
      self.assertIn('ANGLEMODE 1\n', f.read())


if __name__ == '__main__':
  unittest.main()
