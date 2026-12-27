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

EM122 = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                     'testdata/mb58/0008_20111219_210356_METEOR_EM122.snipped.all')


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

  def testPingsWithoutPulseWidth(self):
    # The pings of these two files have no pulse width. MBIO cannot calculate their amplitudes,
    # neither before nor after processing: no other amplitudes may appear.
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    for mb_format in ('42', '43'):
      with self.subTest(format=mb_format), tempfile.TemporaryDirectory() as folder:
        shutil.copy(os.path.join(testdata, 'mb' + mb_format, 'TN136HS.309.snipped.mb' + mb_format),
                    os.path.join(folder, 'raw'))
        self.run_program(folder, 'mbset', '-F' + mb_format, '-Iraw', '-PROLLBIASMODE:1', '-PROLLBIAS:1.0')
        self.run_program(folder, 'mbprocess', '-F' + mb_format, '-Iraw', '-Oprocessed')
        raw, processed = [self.run_program(folder, 'mblist', '-F' + mb_format, '-I' + name, '-MA', '-U3', '-ON#B')
                          for name in ('raw', 'processed')]
        self.assertEqual(2 * 59, len(raw.splitlines()))
        self.assertEqual(raw, processed)

  def testAnglesWithOtherDraft(self):
    # The draft and the heave move the sonar with the soundings, so corrections by angle stay the same,
    # also in data like these, where the draft leaves out the heave.
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'testdata/mb58/0008_20111219_210356_METEOR_EM122.snipped.all')
    with tempfile.TemporaryDirectory() as tmp:
      shutil.copy(src, os.path.join(tmp, 'raw.all'))
      self.run_program(tmp, 'mbpreprocess', '--input=raw.all', '--format=58')
      with open(os.path.join(tmp, 'levels.txt'), 'w') as f:  # 1 dB for each degree
        f.write('# table: 0\n# nangles: 3\n# time: 2011/12/19 21:03:56.000000 1324328636.000000\n'
                '-90.0 -100.0 1.0\n0.0 -10.0 1.0\n90.0 -100.0 1.0\n')

      def processed(name, *parameters):
        shutil.copy(os.path.join(tmp, 'raw.mb59'), os.path.join(tmp, name + '.mb59'))
        self.run_program(tmp, 'mbset', '-F59', '-I%s.mb59' % name, '-PAMPCORRFILE:levels.txt', '-PAMPCORRTYPE:0',
                         '-PAMPCORRANGLE:30.0', '-PAMPCORRSLOPE:0', *['-P' + parameter for parameter in parameters])
        self.run_program(tmp, 'mbprocess', '-F59', '-I%s.mb59' % name)
        rows = self.run_program(tmp, 'mblist', '-F59', '-I%sp.mb59' % name, '-MA', '-OzB').splitlines()
        return [[float(value) for value in row.split()] for row in rows]

      before = processed('before', 'DRAFTOFFSET:0.0')
      self.assertGreater(len(before), 700)
      for name in 'DRAFTOFFSET', 'HEAVEOFFSET':  # 60 m, as the levels are stored in steps of 0.1 dB
        with self.subTest(name=name):
          after = processed(name, name + ':60.0')
          self.assertEqual(len(after), len(before))
          for (depth, level), (depth_before, level_before) in zip(after, before):
            self.assertAlmostEqual(depth, depth_before + 60.0, delta=0.002)
            self.assertAlmostEqual(level, level_before, delta=0.101)

  def soundings(self, swath, env=None):
    """Depth, acrosstrack distance, alongtrack distance and sonar depth of every good beam."""
    mblist = os.path.join(os.path.dirname(os.path.abspath(self.cmd)), 'mblist')
    listing = subprocess.check_output([mblist, '-I' + swath, '-F58', '-MA', '-OzDEc'], env=env)
    return [[float(value) for value in line.split()] for line in listing.decode().splitlines()]

  def raytrace(self, options):
    """Soundings of a real EM122 file recalculated by raytracing with these mbset options."""
    bindir = os.path.dirname(os.path.abspath(self.cmd))
    # mbprocess runs mbinfo and mblist by name: use the built programs, not an installed MB-System
    env = dict(os.environ, PATH=bindir + os.pathsep + os.environ.get('PATH', ''))
    with tempfile.TemporaryDirectory() as tmp:
      shutil.copy(EM122, os.path.join(tmp, 'in.mb58'))
      with open(os.path.join(tmp, 'svp.txt'), 'w') as f:
        f.write('0 1456\n2 1470\n6 1480\n100 1500\n6000 1550\n')  # slow water at the surface
      with open(os.path.join(tmp, 'tide.txt'), 'w') as f:
        f.write('0 3\n4000000000 3\n')
      for cmd in (['mbset', '-PSVPFILE:svp.txt', '-POUTFILE:out.mb58'] + options, ['mbprocess']):
        subprocess.check_output([os.path.join(bindir, cmd[0]), '-Iin.mb58', '-F58'] + cmd[1:],
                                stderr=subprocess.STDOUT, cwd=tmp, env=env)
      return self.soundings(os.path.join(tmp, 'out.mb58'), env)

  def testTideWithRaytracing(self):
    # The tide lifts the sonar and the sea surface together, so the sonar stays at the same
    # depth in the sound velocity profile. With a tide of 3 m all depths are 3 m smaller than
    # without a tide and the distances are the same, also for a sonar only 2 m deep.
    original = self.soundings(EM122)
    for options in (['-PANGLEMODE:0'], ['-PANGLEMODE:1'], ['-PANGLEMODE:0', '-PDRAFT:2']):
      with self.subTest(options=options):
        without = self.raytrace(options)
        self.assertEqual(len(original), len(without))
        self.assertGreater(abs(original[0][0] - without[0][0]), 10)  # was recalculated
        tide = self.raytrace(options + ['-PTIDEFILE:tide.txt', '-PTIDEFORMAT:1'])
        self.assertEqual(len(original), len(tide))
        for a, b in zip(without, tide):
          for expected, value in zip((a[0] - 3, a[1], a[2], a[3] - 3), b):
            self.assertAlmostEqual(expected, value, delta=0.01)

  # TODO(schwehr): Add tests of actual usage.


if __name__ == '__main__':
  unittest.main()
