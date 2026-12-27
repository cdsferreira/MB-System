#!/usr/bin/env python3

"""Tests of swath files with heave in format 71 (MBF_MBLDEOIH).

The sonar depth of a ping is the draft plus the heave. The tests use a real EM 120 file of
format 56 with up to 1.15 m of heave, and its copy in format 71.
"""

import os
import shutil
import subprocess
import tempfile
import unittest


class MbldeoihFormatTest(unittest.TestCase):

  def setUp(self):
    tmp = tempfile.TemporaryDirectory()
    self.addCleanup(tmp.cleanup)
    self.tmp = tmp.name
    self.utilities = os.path.abspath('../../src/utilities')
    self.mbnavadjust = os.path.abspath('../../src/mbnavadjust')
    self.env = dict(os.environ, PATH=self.utilities + os.pathsep + os.environ.get('PATH', ''))
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    shutil.copy(os.path.join(testdata, 'mb56', 'nbp1403-filtered-em120.mb56'), os.path.join(self.tmp, 'line.mb56'))
    self.Run('mbcopy', '-F56/71', '-Iline.mb56', '-Oline.mb71')

  def Run(self, program, *args, directory=None):
    return subprocess.run([os.path.join(directory or self.utilities, program)] + list(args), cwd=self.tmp,
                          env=self.env, check=True, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL).stdout.decode('latin-1')

  def List(self, name, file_format, columns, *args, program='mblist'):
    """The values that mblist gives, one row for each ping or, with -MA, for each sounding."""
    output = self.Run(program, '-F' + file_format, '-I' + name, '-O' + columns, *args)
    return [[float(x) for x in line.split()] for line in output.splitlines()]

  def Process(self, name, file_format, output, *parameters):
    if os.path.exists(os.path.join(self.tmp, name + '.par')):
      os.unlink(os.path.join(self.tmp, name + '.par'))
    self.Run('mbset', '-F' + file_format, '-I' + name, '-POUTFILE:' + output, *parameters)
    self.Run('mbprocess', '-F' + file_format, '-I' + name, '-P')

  def testCorrectionsOfMbprocess(self):
    with open(os.path.join(self.tmp, 'tide.txt'), 'w') as f:
      f.write('1262304000.0 3.0\n1577836800.0 3.0\n')
    with open(os.path.join(self.tmp, 'attitude.txt'), 'w') as f:
      # time, roll and pitch of the pings, and no heave
      for ping in self.Run('mblist', '-F71', '-Iline.mb71', '-OMRP').splitlines():
        f.write(' '.join(ping.split()) + ' 0.0\n')
    before = self.List('line.mb71', '71', 'zcpr', '-MA')
    self.assertEqual(572, len(before))
    self.assertGreater(max(abs(heave) for _, _, _, heave in before), 1.1)
    for _, sonardepth, draft, heave in before:
      self.assertAlmostEqual(sonardepth, draft + heave, delta=0.0002)

    for name, parameters, change in (('draft', ['-PDRAFTOFFSET:0.0'], lambda heave: 0.0),
                                     ('tide', ['-PTIDEFILE:tide.txt', '-PTIDEFORMAT:1'], lambda heave: -3.0),
                                     ('no heave', ['-PATTITUDEFILE:attitude.txt', '-PATTITUDEFORMAT:1',
                                                   '-PATTITUDEMODE:1', '-PDRAFTOFFSET:0.0'], lambda heave: -heave)):
      with self.subTest(correction=name):
        self.Process('line.mb71', '71', 'out.mb71', *parameters)
        after = self.List('out.mb71', '71', 'zcpr', '-MA')
        self.assertEqual(len(before), len(after))
        for x, y in zip(before, after):
          # the format has depths in steps of 0.1 m here, in 3000 m of water
          self.assertAlmostEqual(x[0] + change(x[3]), y[0], delta=0.12)
          self.assertAlmostEqual(x[1] + change(x[3]), y[1], delta=0.0002)

  def testSonarDepthOfMbnavlist(self):
    for file_format in '56', '71':
      with self.subTest(format=file_format):
        self.assertEqual(self.List('line.mb' + file_format, file_format, 'cr'),
                         self.List('line.mb' + file_format, file_format, 'cr', '-K1', program='mbnavlist'))

  def CheckProject(self, name, file_format, *options):
    """Import a file into a new project, repair the project, and compare the sonar depths of both."""
    with open(os.path.join(self.tmp, 'list.mb-1'), 'w') as f:
      f.write(name + ' ' + file_format + '\n')
    project = name.replace('.', '_') + '.nvh'
    self.Run('mbnavadjustmerge', '--create-project=' + project, '--import=list.mb-1:-1', directory=self.mbnavadjust)
    self.Run('mbnavadjustmerge', '--input=' + project, '--output=fixed_' + project, *options,
             directory=self.mbnavadjust)
    pings = {'%.6f' % time: sonardepth for time, sonardepth in self.List(name, file_format, 'Mc')}
    for nvh in project, 'fixed_' + project:
      with open(os.path.join(self.tmp, nvh), encoding='latin-1') as f:
        snavs = [line.split() for line in f if line.startswith('SNAV')]
      self.assertEqual(2, len(snavs))
      for snav in snavs:
        self.assertAlmostEqual(pings[snav[4]], float(snav[7]), delta=0.0002)

  def testSonarDepthInMbnavadjustProject(self):
    for file_format in '56', '71':
      with self.subTest(format=file_format):
        # the depths can be taken again from the navigation files inside the project
        self.CheckProject('line.mb' + file_format, file_format, '--fix-sensordepth')
        # and these files can be made again, also if mbprocess wrote a fnv file, which has the draft
        self.Process('line.mb' + file_format, file_format, 'processed.mb' + file_format, '-PDRAFTOFFSET:0.0')
        self.CheckProject('processed.mb' + file_format, file_format, '--remake-mb166-files', '--fix-sensordepth')

  def testSonarDepthOfCopy(self):
    expected = self.List('line.mb56', '56', 'cr')
    self.assertGreater(max(abs(heave) for _, heave in expected), 1.1)
    self.assertEqual(expected, self.List('line.mb71', '71', 'cr'))

  def testSonarDepthInFbtFileOfMbpreprocess(self):
    self.Run('mbpreprocess', '--input=line.mb56', '--format=56')
    fbt = [name for name in os.listdir(self.tmp) if name.endswith('.fbt')]
    self.assertEqual(1, len(fbt))
    output = fbt[0][:-len('.fbt')]
    self.assertEqual(self.List(output, output.rsplit('.mb', 1)[1], 'c'), self.List(fbt[0], '71', 'c'))

  def testSonarDepthOfFilteredFile(self):
    self.Run('mbfilter', '-F56', '-Iline.mb56', '-A2', '-S1/3/3')
    self.assertEqual(self.List('line.mb56', '56', 'cr'), self.List('line.mb56.ffs', '71', 'cr'))


if __name__ == '__main__':
  unittest.main()
