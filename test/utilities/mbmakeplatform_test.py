#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbmakeplatform command line app."""

import lzma
import os
import re
import shlex
import subprocess
import tempfile
import unittest


class MbmakeplatformTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbmakeplatform'

  def testNoArgs(self):
    cmd = [self.cmd]
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertEqual('', output.strip())

  def testHelp(self):
    cmd = [self.cmd, '--help']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('creates or modifies an MB-System platform file', output)
    self.assertIn('usage:', output)
    self.assertIn('--input=plffile', output)
    self.assertIn('--modify-time-latency-model=file', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '--help', '-verbose', '--verbose']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('creates or modifies an MB-System platform file', output)
    self.assertIn('usage:', output)
    self.assertIn('--input=plffile', output)
    self.assertIn('--modify-time-latency-model=file', output)
    # No extra dbg2 info.


class MbmakeplatformSensorsTest(unittest.TestCase):
  """Sensors and their offsets, on the platform of a Kongsberg KMALL file (EM304, NOAA Ship Okeanos Explorer)."""

  def setUp(self):
    tmp = tempfile.TemporaryDirectory()
    self.addCleanup(tmp.cleanup)
    self.dir = tmp.name
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, 'EX2101_0351_cut.kmall.xz')) as f:
      self.write('raw.kmall', f.read())
    self.assertEqual(self.make('--swath=raw.kmall', '--swath-format=261', '--output=own.plf')[0], 0)
    self.own = self.lines('own.plf')

  def write(self, name, data):
    with open(os.path.join(self.dir, name), 'wb' if isinstance(data, bytes) else 'w') as f:
      f.write(data)

  def lines(self, name):
    """The lines of a platform file without comments and without those that name the program and the time."""
    with open(os.path.join(self.dir, name)) as f:
      lines = [line.split('##')[0].split() for line in f]
    return [line for line in lines if line and line[0] not in ('MB-SYSTEM_VERSION', 'ORIGIN')]

  def make(self, *args):
    """Runs mbmakeplatform and returns its exit code and messages."""
    process = subprocess.run([os.path.abspath('../../src/utilities/mbmakeplatform')] + list(args), cwd=self.dir,
                             stderr=subprocess.PIPE, text=True)
    return process.returncode, process.stderr

  def changed(self, *args):
    """The new lines of the platform after some options."""
    code, messages = self.make('--input=own.plf', '--output=new.plf', *args)
    self.assertEqual((code, messages), (0, ''))
    return [line for line in self.lines('new.plf') if line not in self.own]

  def refused(self, *args):
    """The message of the program, which stops without writing a platform file."""
    code, messages = self.make('--input=own.plf', '--output=refused.plf', *args)
    self.assertEqual(code, 9, messages)
    self.assertFalse(os.path.exists(os.path.join(self.dir, 'refused.plf')))
    return messages

  def testValues(self):
    """The values of an option are used as they are given or refused with a message."""
    self.assertEqual(self.changed('--modify-sensor=0', '--modify-offsets=1/1.5/2.5/-3.5/0.1/-0.2/0.3'),
                     ['OFFSET_POSITION 0 1 1.500000 2.500000 -3.500000'.split(),
                      'OFFSET_ATTITUDE 0 1 0.100000 -0.200000 0.300000'.split()])
    self.assertEqual(self.changed('--modify-sensor=1', '--modify-time-latency=0.25'),
                     [['SENSOR_TIME_LATENCY_STATIC', '1', '0.250000']])
    self.assertEqual(self.changed('--set-source-heave=0'), [['SOURCE_HEAVE', '0']])
    for value in ('0,1.5,2.5,3.5,0.1,0.2,0.3', '0/1.5/2.5/3.5/0.1/0.2', '0/--1.5/2.5/3.5/0.1/0.2/0.3',
                  '0/1.5/2.5/3.5/0.1/O.2/0.3', '2/1.5/2.5/3.5/0.1/0.2/0.3'):
      with self.subTest(value=value):
        self.assertIn('--modify-offsets=' + value, self.refused('--modify-sensor=0', '--modify-offsets=' + value))
    for option in ('--sensor-offsets=1,2,3,0,0,0', '--sensor-offset-positions=1,5/2,5/3,5', '--sensor-offset-angles=1/2',
                   '--sensor-time-latency=0,25', '--sensor-time-latency=250ms'):
      with self.subTest(option=option):
        self.assertIn(option, self.refused('--add-sensor-ins', option, '--end-sensor'))
    for option in ('--modify-sensor=sonar', '--modify-sensor=99', '--set-source-heave=99', '--set-source-heave=sonar'):
      with self.subTest(option=option):
        self.assertIn(option, self.refused(option))

  def testTimes(self):
    """The time interval of a platform is read as the man page gives it, or with a blank and colons."""
    for text in ('2021/05/02/10/20/30.250000', '2021/05/02 10:20:30.250000'):
      with self.subTest(time=text):
        self.assertEqual(self.changed('--platform-start-time=' + text, '--platform-end-time=' + text),
                         [['START_TIME_D', '1619950830.250000'], ['END_TIME_D', '1619950830.250000']])
    self.refused('--platform-start-time=2021-05-02T10:20:30')

  def testLatencyFile(self):
    """A file of time latencies holds times in seconds since 1970 and latencies."""
    options = ('--modify-sensor=1', '--modify-time-latency-model=table.txt')
    self.write('table.txt', '# time latency\n1600000000.0 0.25\n\n1700000000.0 0.5  # after the repair\n')
    self.assertEqual(self.changed(*options), [['SENSOR_TIME_LATENCY_MODEL', '1', '2'], ['1600000000.000000', '0.250000'],
                                              ['1700000000.000000', '0.500000']])
    for line in ('2021 05 02 10 20 30.0 0.25', '2021/05/02 10:20:30.0 0.25', '1650000000.0,0.25', '1650000000.0',
                 '1650000000.0 0,25'):
      with self.subTest(line=line):
        self.write('table.txt', '1600000000.0 0.25\n' + line + '\n')
        self.assertIn(line, self.refused(*options))

  def testOrderOfOptions(self):
    """No sensor is lost or gets the values of another one."""
    number = [int(line[1]) for line in self.own if line[0] == 'PLATFORM_NUM_SENSORS'][0]
    add = ('--add-sensor-ins', '--sensor-model=X', '--sensor-offsets=1/2/3/0.1/0.2/0.3')
    added = [('PLATFORM_NUM_SENSORS %d' % (number + 1)).split(), ('SENSOR_TYPE %d 101' % number).split(),
             ('SENSOR_MODEL %d X' % number).split(), ['SENSOR_MANUFACTURER', str(number)],
             ['SENSOR_SERIALNUMBER', str(number)], ('SENSOR_CAPABILITY1 %d 0' % number).split(),
             ('SENSOR_CAPABILITY2 %d 0' % number).split(), ('SENSOR_NUM_OFFSETS %d 1' % number).split(),
             ('OFFSET_POSITION %d 0 1.000000 2.000000 3.000000' % number).split(),
             ('OFFSET_ATTITUDE %d 0 0.100000 0.200000 0.300000' % number).split()]
    modify = ('--modify-sensor=0', '--modify-offset-positions=0/7/8/9')
    modified = [['OFFSET_POSITION', '0', '0', '7.000000', '8.000000', '9.000000']]
    self.assertEqual(self.changed(*add, '--end-sensor'), added)
    self.assertCountEqual(self.changed(*modify, '--end-sensor', *add, '--end-sensor'), added + modified)
    self.assertCountEqual(self.changed(*modify, *add, '--end-sensor'), added + modified)
    self.assertCountEqual(self.changed(*add, '--end-sensor', *modify), added + modified)
    self.assertIn('--end-sensor', self.refused(*add))
    self.assertIn('--end-sensor', self.refused(*add, *add, '--end-sensor'))
    self.assertIn('--end-sensor', self.refused(*add, *modify))
    self.assertIn('--end-sensor', self.refused(*add, '--set-source-heave=0', '--end-sensor'))
    self.assertIn('--modify-offsets', self.refused('--modify-offsets=0/1/2/3/0/0/0'))
    self.assertIn('--sensor-offsets', self.refused('--modify-sensor=0', '--sensor-offsets=1/2/3/0/0/0'))
    self.assertIn('--modify-offset-positions', self.refused(*modify, '--modify-sensor-camera',
                                                            '--modify-offset-positions=0/5/5/5'))

  def testManPageExamples(self):
    """The commands of the man page give the platform file that it shows."""
    page = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../src/man/man1/mbmakeplatform.1')
    with open(page, encoding='latin-1') as f:
      text = f.read()
    text = re.sub(r'^\.br\n', '', text[text.index('.SH EXAMPLES'):], flags=re.M)
    commands = re.findall(r'^mbmakeplatform (.*?[^\\])$', text, re.S | re.M)
    files = re.findall(r'^\t## MB-System Platform Definition File\n((?:\t.*\n)+)', text, re.M)
    self.assertEqual((len(commands), len(files)), (2, 2))
    for command, shown in zip(commands, files):
      args = shlex.split(command.replace('\\\\\n', ' '))
      with self.subTest(command=args[0]):
        self.assertEqual(self.make(*args), (0, ''))
        self.write('shown.plf', shown)
        self.assertEqual(self.lines('shown.plf'), self.lines(args[0].split('=')[1]))


if __name__ == '__main__':
  unittest.main()
