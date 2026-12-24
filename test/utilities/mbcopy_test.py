#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbcopy command line app."""

import os
import struct
import subprocess
import tempfile
import unittest


class MbcopyTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbcopy'

  def testNoArgs(self):
    cmd = [self.cmd]
    raised = False
    try:
      subprocess.check_output(cmd, stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(3, e.returncode)
      self.assertIn(b'MBIO Error returned from function <mb_format>', e.output)
      self.assertIn(b'initialization failed', e.output)

    self.assertTrue(raised)

  def testHelp(self):
    cmd = [self.cmd, '-h']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('copies an input swath sonar data file to an output', output)
    self.assertIn('-Qsleep_factor', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('copies an input swath sonar data file to an output', output)
    self.assertIn('-Qsleep_factor', output)
    self.assertIn('dbg2', output)
    self.assertIn('lonflip', output)
    self.assertIn('fbtversion:', output)

  def testTooManyStripModes(self):
    cmd = [self.cmd, '-n', '-n', '-n']
    try:
      output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
      self.assertFalse(output)  # Should always fail if it gets here.
    except subprocess.CalledProcessError as e:
      self.assertEqual(9, e.returncode)
      output = e.output.decode()
      self.assertIn('Gave -n more than twice.', output)

  def testDslRecordHeaders(self):
    # The two bytes of a DSL 120 record header that have no meaning are written as 0.
    for file_format in 111, 112:
      with self.subTest(format=file_format), tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           'testdata/mb%d/TN136HS.309.snipped.mb%d' % (file_format, file_format))
        copy = os.path.join(tmp, 'copy.mb%d' % file_format)
        subprocess.check_output([self.cmd, '-F%d/%d' % (file_format, file_format), '-I' + src, '-O' + copy],
                                stderr=subprocess.STDOUT)
        with open(copy, 'rb') as f:
          data = f.read()
        records = 0
        start = 0
        while start < len(data):
          self.assertEqual(b'\0\0', data[start + 106:start + 108])
          records += 1
          start += struct.unpack_from('>I', data, start + 4)[0]
        self.assertGreater(records, 17)

  # TODO(schwehr): Add tests of actual usage.


if __name__ == '__main__':
  unittest.main()
