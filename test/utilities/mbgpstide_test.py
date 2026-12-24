#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbgpstide command line app."""

import lzma
import os
import struct
import subprocess
import tempfile
import unittest


class MbgpstideTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbgpstide'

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
    self.assertIn('generates tide files from the GPS altitude data', output)
    self.assertIn('usage:', output)
    self.assertIn('-Usource,sensor', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('generates tide files from the GPS altitude data', output)
    self.assertIn('usage:', output)
    self.assertIn('-Usource,sensor', output)
    self.assertIn('dbg2', output)
    self.assertIn('read_file:', output)


class MbgpstideHeightsTest(unittest.TestCase):
  """The tide values that mbgpstide calculates from the heights in a file."""

  def setUp(self):
    self.cmd_dir = os.path.abspath('../../src/utilities')
    self.env = dict(os.environ)
    self.env['PATH'] = self.cmd_dir + os.pathsep + self.env.get('PATH', '')
    tmpdir = tempfile.TemporaryDirectory()
    self.addCleanup(tmpdir.cleanup)
    self.dir = tmpdir.name

  def write(self, name, content):
    with open(os.path.join(self.dir, name), 'wb') as f:
      f.write(content)

  def run_program(self, program, *args):
    result = subprocess.run([os.path.join(self.cmd_dir, program)] + list(args), cwd=self.dir, env=self.env,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if program == 'mbgpstide' and '-F121' in args and b'not initialized for reading' in result.stderr:
      self.skipTest('built without GSF')
    self.assertEqual(0, result.returncode, result.stderr.decode())
    return result.stdout.decode(), result.stderr.decode()

  def tides(self, name):
    # the values of a tide file made with -A1
    with open(os.path.join(self.dir, name)) as f:
      return [tuple(float(value) for value in line.split()) for line in f if not line.startswith('#')]

  def testKmallWaterLevel(self):
    # The height of the vessel reference point differs by 0.130 m between the two pings of an EM304 because of
    # heave, that of the water level (the first minus the height of the water level relative to it) by 0.010 m.
    name = 'EX2101_0351_cut.kmall'
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, name + '.xz')) as f:
      content = f.read()
    heights = []
    start = 0
    while start < len(content):
      size, kind = struct.unpack_from('<I4s', content, start)
      # the first swath of each ping
      if kind == b'#MRZ' and content[start + 29] == 0:
        info = start + 24 + struct.unpack_from('<H', content, start + 24)[0]
        water_level, = struct.unpack_from('<f', content, info + 108)
        height, = struct.unpack_from('<f', content, info + 140)
        heights.append((height, height - water_level))
      start += size
    self.assertEqual(2, len(heights))
    self.assertAlmostEqual(0.130, heights[0][0] - heights[1][0], places=3)
    self.assertAlmostEqual(0.010, heights[0][1] - heights[1][1], places=3)
    mean = (heights[0][1] + heights[1][1]) / 2.0

    self.write(name, content)
    self.run_program('mbpreprocess', '--input=' + name, '--format=261')
    for filename in (name, 'EX2101_0351_cut.mb261'):
      _, messages = self.run_program('mbgpstide', '-F261', '-I' + filename, '-A1', '-M')
      self.assertIn('2 records read', messages)
      values = self.tides(filename + '.gps.tde')
      self.assertEqual(1, len(values))
      self.assertEqual(1619914500.0, values[0][0])
      self.assertAlmostEqual(mean, values[0][1], places=3)

    # mbprocess takes the height of the water level off the depths
    self.run_program('mbprocess', '-F261', '-IEX2101_0351_cut.mb261')
    depths = []
    for filename in ('EX2101_0351_cut.mb261', 'EX2101_0351_cutp.mb261'):
      output, _ = self.run_program('mblist', '-F261', '-I' + filename, '-MA', '-Oz')
      depths.append([float(value) for value in output.split()])
    self.assertEqual(3152, len(depths[0]))
    for depth, processed in zip(*depths):
      self.assertAlmostEqual(depth - mean, processed, delta=0.002)

  def testVehicleWithoutHeights(self):
    # A file without heights gets no values and a warning.
    name = 'EX2101_0351_cut.kmall'
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, name + '.xz')) as f:
      content = bytearray(f.read())
    start = 0
    while start < len(content):
      size, kind = struct.unpack_from('<I4s', content, start)
      if kind == b'#MRZ':
        info = start + 24 + struct.unpack_from('<H', content, start + 24)[0]
        struct.pack_into('<f', content, info + 140, 0.0)
      start += size
    self.write(name, content)
    _, messages = self.run_program('mbgpstide', '-F261', '-I' + name, '-A1', '-M')
    self.assertIn('Warning: no heights were found in ' + name, messages)
    self.assertEqual([], self.tides(name + '.gps.tde'))
    self.assertFalse(os.path.exists(os.path.join(self.dir, name + '.par')))

  def gsf(self, pings):
    # a GSF file with two beams in each ping (time, height above the ellipsoid)
    def record(kind, data):
      return struct.pack('>II', len(data), kind) + data
    content = record(1, b'GSF-v03.09\0\0')
    for time, height in pings:
      header = struct.pack('>IIiiHHHHhiHhhhHHiiih', time, 0, 100000000, 500000000, 2, 1, 0, 0, 0, 0, 9000, 0, 0, 0,
                           9000, 500, round(1000 * height), 9999990, 0, 0)
      self.assertEqual(56, len(header))
      scale_factors = struct.pack('>IIIiIIi', 2, 1 << 24, 100, 0, 2 << 24, 100, 0)
      content += record(2, header + struct.pack('>I', 100 << 24 | len(scale_factors)) + scale_factors
                        + struct.pack('>IHH', 1 << 24 | 4, 2000, 2100) + struct.pack('>Ihh', 2 << 24 | 4, -1000, 1000))
    return content

  def testGsfHeightNotKnown(self):
    # 9999.99 m in a GSF file means that the height is not known.
    self.write('a.mb121', self.gsf([(1000000000, 9999.99), (1000000010, 25.5), (1000000020, 25.7)]))
    self.write('none.mb121', self.gsf([(1000000000, 9999.99), (1000000010, 9999.99)]))
    self.run_program('mbgpstide', '-F121', '-Ia.mb121', '-A1', '-Oa.txt')
    self.assertEqual([(999999900.0, 25.6)], self.tides('a.txt'))
    _, messages = self.run_program('mbgpstide', '-F121', '-Inone.mb121', '-A1', '-M')
    self.assertIn('Warning: no heights were found in none.mb121', messages)
    self.assertEqual([], self.tides('none.mb121.gps.tde'))
    self.assertFalse(os.path.exists(os.path.join(self.dir, 'none.mb121.par')))

  def testLastInterval(self):
    # The last interval of a file is written to the tide file of this file, not to that of the next one. A single
    # tide file has one value for an interval with parts of two files.
    self.write('a.mb121', self.gsf([(1000000000, 25.5), (1000000300, 26.0), (1000000310, 26.2)]))
    self.write('b.mb121', self.gsf([(1000000330, 26.7), (1000000600, 27.0)]))
    self.write('list.mb-1', b'a.mb121 121\nb.mb121 121\n')
    self.run_program('mbgpstide', '-F-1', '-Ilist.mb-1', '-A1')
    self.assertEqual([(999999900.0, 25.5), (1000000200.0, 26.1)], self.tides('a.mb121.gps.tde'))
    self.assertEqual([(1000000200.0, 26.7), (1000000500.0, 27.0)], self.tides('b.mb121.gps.tde'))
    self.run_program('mbgpstide', '-F-1', '-Ilist.mb-1', '-A1', '-Oone.txt')
    self.assertEqual([(999999900.0, 25.5), (1000000200.0, 26.3), (1000000500.0, 27.0)], self.tides('one.txt'))


if __name__ == '__main__':
  unittest.main()
