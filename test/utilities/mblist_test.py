#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mblist command line app."""

import os
import struct
import subprocess
import tempfile
import unittest


class MblistTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mblist'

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
    self.assertIn('prints the specified contents of a swath data', output)
    self.assertIn('usage:', output)
    self.assertIn('-Zsegment', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('prints the specified contents of a swath data', output)
    self.assertIn('usage:', output)
    self.assertIn('-Zsegment', output)
    self.assertIn('dbg2', output)
    self.assertIn('lonflip', output)
    self.assertIn('projection_pars:', output)

  def testUnknownSpeed(self):
    # The M3 sonar writes 65534 cm/s in the position records of .all files if it does not know the speed, others write
    # 65535. In both cases the speed comes from the positions.
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'testdata/mb58/0008_20111219_210356_METEOR_EM122.snipped.all')

    def with_speed(data, kind, offset, speed):
      # the data with this speed in all records of one kind
      data = bytearray(data)
      start = 0
      while start < len(data):
        if data[start + 5] == kind:
          struct.pack_into('<H', data, start + offset, speed)
        start += 4 + struct.unpack_from('<I', data, start)[0]
      return data

    with tempfile.TemporaryDirectory() as tmpdir:
      def pings(name, iformat, data):
        with open(os.path.join(tmpdir, name), 'wb') as f:
          f.write(data)
        output = subprocess.check_output([self.cmd, '-F%d' % iformat, '-I' + os.path.join(tmpdir, name), '-OXYS'],
                                         stderr=subprocess.DEVNULL).decode()
        self.assertGreater(len(output.splitlines()), 0)
        return output

      with open(src, 'rb') as f:
        data = f.read()
      first = pings('m3.mb58', 58, with_speed(data, ord('P'), 30, 65534))
      self.assertEqual(pings('other.mb58', 58, with_speed(data, ord('P'), 30, 65535)), first)
      self.assertLess(max(float(line.split()[2]) for line in first.splitlines()), 40.0)

      # files that mbpreprocess wrote before have this speed in the ping records
      subprocess.check_output(['../../src/utilities/mbpreprocess', '--input=' + os.path.join(tmpdir, 'm3.mb58'),
                               '--format=58'], stderr=subprocess.STDOUT)
      with open(os.path.join(tmpdir, 'm3.mb59'), 'rb') as f:
        data = f.read()
      for line in pings('old.mb59', 59, with_speed(data, 0xE5, 36, 65534)).splitlines():
        self.assertLess(float(line.split()[2]), 40.0)

  def testInvalidBeamRange(self):
    # An unparsable beam range used to leave the beam range uninitialized,
    # so mblist could loop over a random number of beams for every ping.
    for arg in ('-MC', '-M5', '-MX', '--beam-range=C', '--beam-range=X'):
      raised = False
      try:
        subprocess.check_output([self.cmd, arg], stderr=subprocess.STDOUT)
      except subprocess.CalledProcessError as e:
        raised = True
        self.assertEqual(9, e.returncode, arg)
        self.assertIn(b'Invalid beam range:', e.output, arg)
        self.assertIn(b'usage:', e.output, arg)
      self.assertTrue(raised, arg)

  def testValidBeamRange(self):
    # Valid beam ranges are accepted; mblist then stops because there is
    # no input file.
    for arg in ('-M10/20', '-MA', '-MX20', '--beam-range=10/20'):
      raised = False
      try:
        subprocess.check_output([self.cmd, arg], stderr=subprocess.STDOUT)
      except subprocess.CalledProcessError as e:
        raised = True
        self.assertEqual(2, e.returncode, arg)
        self.assertNotIn(b'Invalid beam range:', e.output, arg)
        self.assertIn(b'Unable to open data list file:', e.output, arg)
      self.assertTrue(raised, arg)

  def testInvalidPixelRange(self):
    # Same as testInvalidBeamRange for the sidescan pixel range.
    for arg in ('-NC', '-N5', '--pixel-range=C'):
      raised = False
      try:
        subprocess.check_output([self.cmd, arg], stderr=subprocess.STDOUT)
      except subprocess.CalledProcessError as e:
        raised = True
        self.assertEqual(9, e.returncode, arg)
        self.assertIn(b'Invalid pixel range:', e.output, arg)
        self.assertIn(b'usage:', e.output, arg)
      self.assertTrue(raised, arg)

  def testValidPixelRange(self):
    for arg in ('-N10/20', '-NA', '--pixel-range=10/20'):
      raised = False
      try:
        subprocess.check_output([self.cmd, arg], stderr=subprocess.STDOUT)
      except subprocess.CalledProcessError as e:
        raised = True
        self.assertEqual(2, e.returncode, arg)
        self.assertNotIn(b'Invalid pixel range:', e.output, arg)
        self.assertIn(b'Unable to open data list file:', e.output, arg)
      self.assertTrue(raised, arg)

  def testDumpModeRadiometry(self):
    # Dump mode 6 prints one line of 22 columns per beam: time, beam, beamflag,
    # acrosstrack, amplitude, amplitude and sidescan level states, sector,
    # frequency, pulse length, absorption, source level, receiver sensitivity,
    # gain, BSN, BSO, crossover angle, calibration offset, range to normal
    # incidence, the mean of the beam's sidescan samples, the beam angle
    # relative to the receive array and the sound speed at the transducer.
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       'testdata/mb58/0008_20111219_210356_METEOR_EM122.snipped.all')
    output = subprocess.check_output([self.cmd, '-I' + src, '-D6']).decode()
    lines = output.splitlines()
    self.assertEqual(2 * 432, len(lines))
    for line in lines:
      self.assertEqual(22, len(line.split('\t')))
    first = lines[0].split('\t')
    self.assertEqual('0', first[1])
    # source level, receiver sensitivity, range loss: without XYZ 88 detection info
    # bit 4 (as in this 2011 file) the beam reflectivity's area is not documented
    self.assertEqual('7', first[5])
    self.assertEqual('31', first[6])  # the same and the angle model
    self.assertEqual('nan', first[11])  # source level is not recorded in .all data
    self.assertEqual('-34.00', first[15])

  def testDumpModeRadiometryTextOnly(self):
    raised = False
    try:
      subprocess.check_output([self.cmd, '-D6', '-A'], stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(9, e.returncode)
      self.assertIn(b'writes text only', e.output)
    self.assertTrue(raised)

  def testDumpModeRadiometryNotAvailable(self):
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata/mb21/TN136HS.309.snipped.mb21')
    raised = False
    try:
      subprocess.check_output([self.cmd, '-I' + src, '-D6'], stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(14, e.returncode)
      self.assertIn(b'Backscatter radiometry is not available for format 21', e.output)
    self.assertTrue(raised)

  def testPingsWithoutPosition(self):
    # Pings of a format 92 file before its first position record have no position: 0, 0.
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata/mb92/TN136HS.309.snipped.mb92')
    output = subprocess.check_output([self.cmd, '-F92', '-I' + src, '-OXYS'], stderr=subprocess.DEVNULL).decode()
    self.assertGreater(len(output.splitlines()), 0)
    for line in output.splitlines():
      self.assertEqual([0.0, 0.0, 0.0], [float(value) for value in line.split()])

  def testPingsWithoutBeams(self):
    # Each record of a file without soundings and sidescan is listed once. A list of soundings is not possible.
    for file_format in 92, 167, 191, 192:
      with self.subTest(format=file_format):
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           'testdata/mb%d/TN136HS.309.snipped.mb%d' % (file_format, file_format))
        cmd = [self.cmd, '-F%d' % file_format, '-I' + src]
        output = subprocess.check_output(cmd + ['-OtXYHSc'], stderr=subprocess.DEVNULL).decode()
        self.assertEqual(2, len(output.splitlines()))
        for options in ['-OXYz'], ['-OXYz', '-M3/5']:
          result = subprocess.run(cmd + options, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
          self.assertEqual(9, result.returncode)
          self.assertEqual(b'', result.stdout)
          self.assertIn(b'Bathymetry data not available', result.stderr)

  # TODO(schwehr): Add tests of actual usage.


if __name__ == '__main__':
  unittest.main()
