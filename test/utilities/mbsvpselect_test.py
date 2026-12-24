#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbsvpselect command line app."""

import lzma
import os
import re
import subprocess
import tempfile
import unittest


class MbsvpselectTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbsvpselect'

  # testNoArgs needs input.

  def testHelp(self):
    cmd = [self.cmd, '-h']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('chooses and implements the best available sound', output)
    self.assertIn('usage:', output)
    self.assertIn('-Pmode[/period_or_range[/seasonal]]', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('chooses and implements the best available sound', output)
    self.assertIn('usage:', output)
    self.assertIn('-Pmode[/period_or_range[/seasonal]]', output)
    self.assertIn('dbg2', output)
    self.assertIn('svplist:', output)
    self.assertIn('zero_test:', output)

  def run_program(self, directory, *command, stdin=subprocess.DEVNULL):
    """Run a program of MB-System in a directory. Returns its messages."""
    programs = os.path.dirname(os.path.abspath(self.cmd))
    env = dict(os.environ)
    env['PATH'] = programs + os.pathsep + env.get('PATH', '')
    with subprocess.Popen([os.path.join(programs, command[0])] + list(command[1:]), cwd=directory, env=env, stdin=stdin,
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, universal_newlines=True) as process:
      try:
        _, messages = process.communicate(timeout=20)
      except subprocess.TimeoutExpired:
        process.kill()
        self.fail('%s does not end' % command[0])
      self.assertEqual(0, process.returncode, messages)
      return messages

  def write(self, directory, name, *lines):
    with open(os.path.join(directory, name), 'w') as f:
      f.write(''.join(line + '\n' for line in lines))

  def make_file(self, directory, test_file, name):
    """Make a mb261 file, its .inf file and the files of its sound speed profiles from a KMALL test file."""
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, test_file)) as f, open(os.path.join(directory, 'line.kmall'), 'wb') as g:
      g.write(f.read())
    self.run_program(directory, 'mbpreprocess', '--input=line.kmall', '--format=261')
    os.rename(os.path.join(directory, 'line.mb261'), os.path.join(directory, name + '.mb261'))
    self.write(directory, 'one.mb-1', name + '.mb261 261')
    self.run_program(directory, 'mbdatalist', '-F-1', '-Ione.mb-1', '-O')
    self.run_program(directory, 'mbsvplist', '-F261', '-I' + name + '.mb261', '-O')

  def select(self, directory, *options, **stdin):
    """Run mbsvpselect without old parameter files. Returns the names of the profile of each file, and the messages."""
    for name in os.listdir(directory):
      if name.endswith('.par'):
        os.remove(os.path.join(directory, name))
    messages = self.run_program(directory, 'mbsvpselect', '--input=datalist.mb-1', '--svplist=svplist.mb-1', *options, **stdin)
    selected = {}
    for name in os.listdir(directory):
      if name.endswith('.par'):
        with open(os.path.join(directory, name)) as f:
          profile = re.search(r'^SVPFILE (.*)$', f.read(), re.M)
        selected[name[:-len('.mb261.par')]] = profile and os.path.basename(profile.group(1))
    return selected, messages

  def testLists(self):
    """Two files of different cruises, each with its own sound speed profile. The same result for all kinds of lists."""
    with tempfile.TemporaryDirectory() as directory:
      for name, test_file in (('a', 'EX2101_0351_cut.kmall.xz'), ('b', 'FKt260517_0002_cut.kmall.xz')):
        self.make_file(directory, test_file, name)
        os.rename(os.path.join(directory, name + '.mb261_000.svp'), os.path.join(directory, name + '.svp'))
      os.mkdir(os.path.join(directory, 'cast 1'))
      with open(os.path.join(directory, 'a.svp')) as f, open(os.path.join(directory, 'cast 1', 'a 1.svp'), 'w') as g:
        g.write(f.read())
      expected = {'a': 'a.svp', 'b': 'b.svp'}
      for method in ('0', '1', '2', '3'):
        self.write(directory, 'datalist.mb-1', 'a.mb261 261', 'b.mb261 261')
        self.write(directory, 'svplist.mb-1', 'a.svp', 'b.svp')
        with self.subTest(method=method):
          self.assertEqual(expected, self.select(directory, '--method=' + method)[0])
      with self.subTest(what='open standard input'):  # it must not wait for a key
        keys, end = os.pipe()
        try:
          self.assertEqual(expected, self.select(directory, stdin=keys)[0])
        finally:
          os.close(keys)
          os.close(end)
      with self.subTest(what='lists in the lists'):
        self.write(directory, 'nested.mb-1', 'b.mb261 261')
        self.write(directory, 'profiles.mb-1', 'a.svp', 'b.svp')
        self.write(directory, 'datalist.mb-1', 'a.mb261 261', 'nested.mb-1 -1')
        self.write(directory, 'svplist.mb-1', 'profiles.mb-1 -1')
        self.assertEqual(expected, self.select(directory)[0])
      with self.subTest(what='names with blanks'):
        self.write(directory, 'svplist.mb-1', 'cast 1/a 1.svp', 'b.svp 1')
        self.assertEqual({'a': 'a 1.svp', 'b': 'b.svp'}, self.select(directory)[0])
      with self.subTest(what='files that are not there'):
        with open(os.path.join(directory, 'a.mb261'), 'rb') as f, open(os.path.join(directory, 'c.mb261'), 'wb') as g:
          g.write(f.read())  # without an .inf file
        self.write(directory, 'datalist.mb-1', 'c.mb261 261', 'a.mb261 261', 'b.mb261 261')
        self.write(directory, 'svplist.mb-1', 'c.svp', 'a.svp', 'b.svp')
        selected, messages = self.select(directory)
        self.assertEqual(expected, selected)
        self.assertIn('No SVP selected for c.mb261', messages)
        self.assertIn('there is no such file: c.svp', messages)


if __name__ == '__main__':
  unittest.main()
