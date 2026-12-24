#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbfilter command line app."""

import os
import shutil
import subprocess
import tempfile
import unittest


class MbfilterTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbfilter'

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
    self.assertIn('applies one or more simple filters', output)
    self.assertIn('boxcar mean', output)
    self.assertIn('fine scale structure', output)
    self.assertIn('-Tthreshold', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('applies one or more simple filters', output)
    self.assertIn('boxcar mean', output)
    self.assertIn('fine scale structure', output)
    self.assertIn('-Tthreshold', output)
    self.assertIn('dbg2', output)
    self.assertIn('lonflip', output)
    self.assertIn('-Cmode/xdim/ldim/iteration', output)

  def testNoFilter(self):
    # without a filter there is no output (EM120, RVIB Nathaniel B. Palmer, survey NBP1403)
    name = 'nbp1403-filtered-em120.mb56'
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb56')
    with tempfile.TemporaryDirectory() as tmpdir:
      shutil.copy(os.path.join(testdata, name), tmpdir)
      for options in ([], ['-S1']):
        result = subprocess.run([os.path.abspath(self.cmd), '-F56', '-I' + name] + options, cwd=tmpdir,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(9, result.returncode)
        self.assertIn(b'No filter specified', result.stdout)
        self.assertEqual([name], os.listdir(tmpdir))
      result = subprocess.run([os.path.abspath(self.cmd), '-F56', '-I' + name, '-S1/3/3'], cwd=tmpdir,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
      self.assertEqual(0, result.returncode)
      self.assertIn(name + '.ffs', os.listdir(tmpdir))

  def testBufferSize(self):
    # the values do not depend on the number of pings in the buffer (EM120, RVIB Nathaniel B. Palmer, survey NBP1403)
    name = 'nbp1403-filtered-em120.mb56'
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb56')
    with open(os.path.join(testdata, name), 'rb') as f:
      data = f.read()
    with tempfile.TemporaryDirectory() as tmpdir:
      with open(os.path.join(tmpdir, 'long.mb56'), 'wb') as f:
        f.write(20 * data)
      for options in (['-D1/5/5/1'], ['-S1/5/4/1'], ['-S1/3/3/3', '-D1/11/7/1']):
        outputs = []
        for size in ('-N5000', '-N10'):
          subprocess.run([os.path.abspath(self.cmd), '-F56', '-Ilong.mb56', '-A1', size] + options, cwd=tmpdir,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=True)
          outputs.append(subprocess.run([os.path.abspath('../../src/utilities/mblist'), '-F71', '-Ilong.mb56.ffa',
                                         '-MA', '-OM#B'], cwd=tmpdir, stdout=subprocess.PIPE,
                                        check=True).stdout.splitlines())
        self.assertGreater(len(outputs[0]), 2000)
        self.assertEqual(outputs[0], outputs[1], msg=str(options))

  # TODO(schwehr): Add tests of actual usage.


if __name__ == '__main__':
  unittest.main()
