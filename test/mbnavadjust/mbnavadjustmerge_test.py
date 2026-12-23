#!/usr/bin/env python3

"""Tests for mbnavadjustmerge command line app."""

import lzma
import os
import subprocess
import tempfile
import unittest


class MbnavadjustmergeTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/mbnavadjust/mbnavadjustmerge'

  def testHelp(self):
    cmd = [self.cmd, '--help']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Program mbnavadjustmerge', output)
    self.assertIn('merges two existing mbnavadjust projects', output)
    self.assertIn('usage: mbnavadjustmerge --input=project_path', output)
    self.assertIn('--remove-file=file', output)
    self.assertIn('--remove-survey=survey', output)

  def testImportSonarDepth(self):
    """The navigation of an imported file has the sonar depth that belongs to the soundings of each ping."""
    utilities = os.path.abspath('../../src/utilities')
    env = dict(os.environ, PATH=utilities + os.pathsep + os.environ.get('PATH', ''))
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'utilities', 'testdata', 'mb261')
    with tempfile.TemporaryDirectory() as tmpdir:
      with lzma.open(os.path.join(testdata, 'EX2101_0351_cut.kmall.xz')) as f, \
           open(os.path.join(tmpdir, 'line.kmall'), 'wb') as g:
        g.write(f.read())
      with open(os.path.join(tmpdir, 'list.mb-1'), 'w') as f:
        f.write('line.kmall 261\n')
      subprocess.run([os.path.abspath(self.cmd), '--create-project=p.nvh', '--import=list.mb-1:-1'], cwd=tmpdir,
                     env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
      # the depths can also be taken again from the navigation files inside the project
      subprocess.run([os.path.abspath(self.cmd), '--input=p.nvh', '--output=q.nvh', '--fix-sensordepth'], cwd=tmpdir,
                     env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
      depths = {}
      for name in 'p.nvh', 'q.nvh':
        with open(os.path.join(tmpdir, name), encoding='latin-1') as f:
          depths[name] = [float(line.split()[7]) for line in f if line.startswith('SNAV')]
      pings = subprocess.run([os.path.join(utilities, 'mblist'), '-F261', '-Iline.kmall', '-Oc'], cwd=tmpdir,
                             env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=True).stdout.split()
    self.assertEqual(len(pings), 2)
    for name, project_depths in depths.items():
      with self.subTest(project=name):
        self.assertEqual(len(project_depths), 2)
        for a, b in zip(project_depths, pings):
          self.assertAlmostEqual(a, float(b), delta=0.0002)


if __name__ == '__main__':
  unittest.main()
