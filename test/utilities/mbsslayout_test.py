#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbsslayout command line app."""

import lzma
import os
import subprocess
import tempfile
import unittest

DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')


class MbsslayoutTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbsslayout'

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
    cmd = [self.cmd, '--help']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('reads sidescan in raw time series form', output)
    self.assertIn('usage:', output)
    self.assertIn('--input=datalist', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '--help', '--verbose', '--verbose']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('reads sidescan in raw time series form', output)
    self.assertIn('usage:', output)
    self.assertIn('--input=datalist', output)
    self.assertIn('dbg2', output)
    self.assertIn('lonflip', output)
    self.assertIn('time_latency_apply:', output)

  def layout(self, folder, *options):
    """Run mbsslayout in a folder, return its messages."""
    r = subprocess.run([os.path.abspath(self.cmd), '--verbose', '--altitude-altitude', '--line-name2=ss'] + list(options),
                       cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=300, check=True)
    return r.stderr.decode()

  def rows(self, folder, program, *options):
    """The numbers that a listing program prints."""
    output = subprocess.check_output([os.path.abspath('../../src/utilities/' + program)] + list(options), cwd=folder,
                                     stderr=subprocess.DEVNULL, timeout=300).decode()
    return [[float(value) for value in line.split()] for line in output.splitlines()]

  def kmall(self, folder):
    """Two pings of an EM304."""
    with lzma.open(os.path.join(DATA, 'mb261', 'EX2101_0351_cut.kmall.xz')) as f:
      data = f.read()
    with open(os.path.join(folder, 'em304.kmall'), 'wb') as f:
      f.write(data)

  def testHeadingFilterAcrossNorth(self):
    # A steady turn through north has the same headings after the filter as before it.
    with tempfile.TemporaryDirectory() as tmp:
      self.kmall(tmp)
      times = [row[0] for row in self.rows(tmp, 'mblist', '-F261', '-I', 'em304.kmall', '-OMH')]
      middle = 0.5 * (times[0] + times[-1])

      def heading(time):
        return (0.5 * (time - middle)) % 360.0

      with open(os.path.join(tmp, 'heading.txt'), 'w') as f:
        for i in range(-300, 301):
          f.write('%.3f %.4f\n' % (middle + 0.1 * i, heading(middle + 0.1 * i)))
      self.layout(tmp, '--input=em304.kmall', '--format=261', '--heading-file=heading.txt', '--heading-file-format=1',
                  '--filter=5', '--filter-apply-heading')
      rows = self.rows(tmp, 'mblist', '-F71', '-I', 'em304_ss.mb71', '-OMH')
      self.assertEqual(len(times), len(rows))
      self.assertGreater(rows[0][1], 350.0)
      self.assertLess(rows[-1][1], 10.0)
      for time, value in rows:
        self.assertLess(abs((value - heading(time) + 180.0) % 360.0 - 180.0), 0.05)

  def testNavigationOfTheRecordsAskedFor(self):
    with tempfile.TemporaryDirectory() as tmp:
      self.kmall(tmp)
      records = self.rows(tmp, 'mbnavlist', '-F261', '-K29', '-I', 'em304.kmall', '-N1', '-OMXY')
      self.layout(tmp, '--input=em304.kmall', '--format=261', '--nav-async=29')
      rows = self.rows(tmp, 'mblist', '-F71', '-I', 'em304_ss.mb71', '-OMXY')
      compared = 0
      for time, lon, lat in rows:
        for before, after in zip(records, records[1:]):
          if before[0] <= time < after[0]:
            part = (time - before[0]) / (after[0] - before[0])
            self.assertAlmostEqual(before[1] + part * (after[1] - before[1]), lon, delta=2.0e-8)
            self.assertAlmostEqual(before[2] + part * (after[2] - before[2]), lat, delta=2.0e-8)
            compared += 1
      self.assertGreater(compared, 0)

  def testListOfFilesWithDifferentFormats(self):
    with tempfile.TemporaryDirectory() as tmp:
      self.kmall(tmp)
      em122 = os.path.join(DATA, 'mb58', '0008_20111219_210356_METEOR_EM122.snipped.all')
      with open(em122, 'rb') as f, open(os.path.join(tmp, 'em122.all'), 'wb') as copy:
        copy.write(f.read())
      for files in (('em304.kmall', 261), ('em122.all', 58)), (('em122.all', 58), ('em304.kmall', 261)):
        with open(os.path.join(tmp, 'list.mb-1'), 'w') as f:
          for name, file_format in files:
            f.write('%s %d\n' % (name, file_format))
        messages = self.layout(tmp, '--input=list.mb-1', '--format=-1')
        for name, file_format in files:
          self.assertIn('Pass 2: Opening input file:  %s %d\n' % (name, file_format), messages)
          counts = messages.split('Pass 2: Records read from input file %s\n' % name)[1]
          self.assertEqual('2', counts.split()[0], name)

  def testPlatformWithoutSource(self):
    # Without a depth sensor in the platform file the sonar gets its position and keeps the depth of the data. Without
    # a source of the position, or of the heading, roll and pitch, it is not moved.
    with tempfile.TemporaryDirectory() as tmp:
      self.kmall(tmp)

      def layout(offsets, missing=None):
        # the position and depth of the sonar at the two pings, and the messages
        subprocess.check_call([os.path.abspath('../../src/utilities/mbmakeplatform'), '--output=ship.plf',
                               '--add-sensor-sonar-multibeam', '--sensor-offsets=' + offsets,
                               '--sensor-source-bathymetry', '--end-sensor', '--add-sensor-ins',
                               '--sensor-offsets=0/0/0/0/0/0'] +
                              ['--sensor-source-' + source for source in ('position', 'depth', 'heading', 'rollpitch')
                               if source != missing] + ['--end-sensor'],
                              cwd=tmp, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        messages = self.layout(tmp, '--input=em304.kmall', '--format=261', '--platform-file=ship.plf')
        rows = self.rows(tmp, 'mblist', '-F71', '-I', 'em304_ss.mb71', '-OXYc')
        self.assertEqual(2, len(rows))
        return rows, messages

      unchanged, messages = layout('0/0/0/0/0/0')
      self.assertNotIn('SOURCE_', messages)
      moved, _ = layout('2/3/-10/0/0/0')
      without_depth, messages = layout('2/3/-10/0/0/0', 'depth')
      for before, both, after in zip(unchanged, moved, without_depth):
        self.assertNotEqual(before[:2], after[:2])
        self.assertEqual(both[:2], after[:2])
        self.assertEqual(before[2], after[2])
        self.assertAlmostEqual(before[2] + 10.0, both[2], delta=0.2)
      self.assertIn('SOURCE_DEPTH', messages)
      for source in ('position', 'heading', 'rollpitch'):
        rows, messages = layout('2/3/-10/0/0/0', source)
        self.assertEqual(unchanged, rows, source)
        self.assertIn('SOURCE_' + source.upper(), messages)

  # TODO(schwehr): Add tests of actual usage.


if __name__ == '__main__':
  unittest.main()
