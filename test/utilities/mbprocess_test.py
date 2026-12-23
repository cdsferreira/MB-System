#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbprocess command line app."""

import os
import shutil
import subprocess
import tempfile
import unittest


class MbprocessTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbprocess'

  def testNoArgs(self):
    cmd = [self.cmd]
    raised = False
    try:
      subprocess.check_output(cmd, stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(2, e.returncode)
      self.assertIn(b'Program <mbprocess> requires an input data', e.output)
      self.assertIn(b'specified with the -I option.', e.output)
      self.assertIn(b'The default input file is "datalist.mb-1".', e.output)
    self.assertTrue(raised)

  def testHelp(self):
    cmd = [self.cmd, '-h']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('processing swath sonar bathymetry', output)
    self.assertIn('mbedit edit save files', output)
    self.assertIn('usage:', output)
    self.assertIn('-S', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('processing swath sonar bathymetry', output)
    self.assertIn('mbedit edit save files', output)
    self.assertIn('usage:', output)
    self.assertIn('-S', output)
    # No dbg2 info.

  def testThemeCorrectionFileMissing(self):
    # A theme correction file (AMPCORRTHEMEFILE) that cannot be read stops mbprocess
    # before any file is processed, rather than correcting without the themes.
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'testdata/mb58/0008_20111219_210356_METEOR_EM122.snipped.all')
    cmd = os.path.abspath(self.cmd)
    mbset = os.path.join(os.path.dirname(cmd), 'mbset')
    with tempfile.TemporaryDirectory() as tmp:
      swath = os.path.join(tmp, os.path.basename(src))
      shutil.copy(src, swath)
      subprocess.check_output([mbset, '-I' + swath, '-F58', '-PAMPCORRFILE:table.aga',
                               '-PAMPCORRTHEMEFILE:missing.btc'], stderr=subprocess.STDOUT, cwd=tmp)
      result = subprocess.run([cmd, '-I' + swath, '-F58'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              cwd=tmp)
      self.assertNotEqual(0, result.returncode)
      self.assertIn('Unable to open theme correction file', result.stdout.decode('utf-8', 'replace'))
      self.assertEqual([], [f for f in os.listdir(tmp) if f.startswith('0008') and f.endswith('p.mb58')])
      self.assertFalse(os.path.exists(swath + '.lck'))

  def run_program(self, directory, program, *args):
    """Runs a program of the build in a directory and returns all that it prints."""
    return subprocess.run([os.path.join(os.path.dirname(os.path.abspath(self.cmd)), program)] + list(args),
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, cwd=directory,
                          check=True).stdout.decode('utf-8', 'replace')

  def testNoParameterFile(self):
    # A file without a parameter file is not processed, and mbprocess says so.
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'testdata/mb58/0008_20111219_210356_METEOR_EM122.snipped.all')
    with tempfile.TemporaryDirectory() as tmp:
      shutil.copy(src, os.path.join(tmp, 'line.mb58'))
      output = self.run_program(tmp, 'mbprocess', '-F58', '-Iline.mb58')
      self.assertIn('Data skipped - parameter file cannot be read: line.mb58.par', output)
      self.assertEqual(['line.mb58'], os.listdir(tmp))
      output = self.run_program(tmp, 'mbprocess', '-F58', '-Imissing.mb58')
      self.assertIn('Data skipped - input file cannot be read: missing.mb58', output)

  def testRepeatedPings(self):
    # KLUGE004 leaves out pings with a time that is not after that of the ping before.
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'testdata/mb58/0008_20111219_210356_METEOR_EM122.snipped.all')
    with open(src, 'rb') as f:
      data = f.read()
    with tempfile.TemporaryDirectory() as tmp:
      soundings = {}
      for name, copies, kluge in ('single', 1, 0), ('twice', 2, 0), ('dropped', 2, 1):
        with open(os.path.join(tmp, name + '.mb58'), 'wb') as f:
          f.write(copies * data)
        self.run_program(tmp, 'mbset', '-F58', '-I%s.mb58' % name, '-PKLUGE004:%d' % kluge, '-PDRAFTOFFSET:0.5')
        self.run_program(tmp, 'mbprocess', '-F58', '-I%s.mb58' % name)
        soundings[name] = self.run_program(tmp, 'mblist', '-F58', '-I%sp.mb58' % name, '-MA', '-OM#zDE')
      self.assertGreater(soundings['single'].count('\n'), 500)
      self.assertEqual(2 * soundings['single'], soundings['twice'])
      self.assertEqual(soundings['single'], soundings['dropped'])

  # TODO(schwehr): Add tests of actual usage.


if __name__ == '__main__':
  unittest.main()
