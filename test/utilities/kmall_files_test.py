#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of whole KMALL files (format 261): the datagrams must be the same behind mbcopy and mbpreprocess.

The survey data are two pings of an EM 304 with two swaths each (NOAA Ship Okeanos Explorer, cruise EX2101, whole
datagrams copied from the raw file). No water column data (#MWC) that can be redistributed exist, so they are made
here: each datagram belongs to a real swath and holds numbers that make misplaced samples visible.
"""

import lzma
import os
import struct
import subprocess
import tempfile
import unittest


def datagrams(data):
  """The datagrams of a KMALL or format 261 file, in their order."""
  start = 0
  while start < len(data):
    size, = struct.unpack_from('<I', data, start)
    yield data[start:start + size]
    start += size


def kind(datagram):
  """The kind of a datagram, e.g. #MRZ."""
  return datagram[4:8].decode()


def select(data, *kinds):
  """The datagrams of some kinds, in their order."""
  return [datagram for datagram in datagrams(data) if kind(datagram) in kinds]


def water_column(swath, version=1, phase=0):
  """A water column datagram for a swath (#MRZ): 12 beams with 0 to 187 samples, and the phase of each sample with 8 bits
  (phase 1) or 16 bits (phase 2)."""
  body = swath[20:36] + struct.pack('<HHHhf', 12, 2, 16, 0, 0.25)
  for sector in range(2):
    body += struct.pack('<fffHh', 0.5 * sector, 26000.0 + 1000.0 * sector, 1.0, sector, 0)
  body += struct.pack('<HHBBBbff', 16, 12, 16, phase, 30, -10, 4000.0, 1500.0)
  for beam in range(12):
    samples = 17 * beam
    body += struct.pack('<fHHHHf', 10.0 * beam - 55.0, beam, 9 * beam, beam // 6, samples, 9.25 * beam)
    body += bytes((beam + 3 * i) % 256 for i in range(samples))
    if phase == 1:
      body += bytes((7 * beam + 5 * i) % 256 for i in range(samples))
    elif phase == 2:
      body += struct.pack('<%dh' % samples, *(100 * beam - 11 * i for i in range(samples)))
  size = 20 + len(body) + 4
  return struct.pack('<I4sB', size, b'#MWC', version) + swath[9:20] + body + struct.pack('<I', size)


def sensor_depth(time, version):
  """A datagram of a depth sensor (#SDE) with the fields of version 1, at the time of another datagram."""
  body = struct.pack('<4H4f2d32s', 8, 0, 1, 0, 52.5, 52.25, 0.25, 1.0, 27.5, -80.25, b'$SBDPT,52.25,0.25\r\n')
  size = 20 + len(body) + 4
  return struct.pack('<I4sB', size, b'#SDE', version) + time[9:20] + body + struct.pack('<I', size)


def with_version(datagram, version):
  """A datagram with another version number."""
  return datagram[:8] + bytes([version]) + datagram[9:]


class KmallFilesTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    cls.programs = os.path.abspath('../../src/utilities')
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    with lzma.open(os.path.join(testdata, 'mb261', 'EX2101_0351_cut.kmall.xz')) as f:
      cls.kmall = f.read()

  def run_program(self, directory, *command):
    """Run a program in a directory: what it writes to the standard output, and its messages."""
    env = dict(os.environ)
    env['PATH'] = self.programs + os.pathsep + env.get('PATH', '')
    result = subprocess.run([os.path.join(self.programs, command[0])] + list(command[1:]), cwd=directory, env=env,
                            check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    return result.stdout.decode(errors='replace'), result.stderr.decode(errors='replace')

  def outputs(self, data, name='line.kmall', options=()):
    """The files that mbcopy and mbpreprocess (with some options) write from a file."""
    with tempfile.TemporaryDirectory() as directory:
      with open(os.path.join(directory, name), 'wb') as f:
        f.write(data)
      self.run_program(directory, 'mbcopy', '-F261/261', '-I' + name, '-Ocopy.mb261')
      self.run_program(directory, 'mbpreprocess', '--input=' + name, '--format=261', *options)
      for output in 'copy.mb261', name.replace('.kmall', '') + '.mb261':
        with open(os.path.join(directory, output), 'rb') as f:
          yield output, f.read()

  def testWaterColumnFile(self):
    for phase in 0, 1, 2:
      water = [water_column(swath, phase=phase) for swath in select(self.kmall, '#MRZ')]
      data = b''.join(select(self.kmall, '#IIP', '#IOP', '#SVP') + water)
      for output, written in self.outputs(data, 'line.kmwcd'):
        with self.subTest(output=output, phase=phase):
          self.assertEqual(select(written, '#MWC'), water)

  def testVersions(self):
    """The versions have to stay: a clock deviation (#SCL) is in nanoseconds in version 0 and in microseconds in version 1,
    a depth sensor datagram (#SDE) of version 0 lacks a field."""
    for clock, depth, swath, water in (0, 0, 2, 1), (1, 1, 3, 2):
      versions = {'#SCL': clock, '#MRZ': swath}
      data = b''.join(with_version(datagram, versions.get(kind(datagram), datagram[8])) +
                      (sensor_depth(datagram, depth) if kind(datagram) == '#SCL' else b'')
                      for datagram in datagrams(self.kmall))
      for output, written in self.outputs(data):
        with self.subTest(output=output, clock=clock):
          self.assertEqual(len(select(data, '#SDE')), 5)
          for name in '#SCL', '#SDE':
            self.assertEqual(sorted(select(written, name)), sorted(select(data, name)))
          self.assertEqual([datagram[:20] for datagram in select(written, '#MRZ')],
                           [datagram[:20] for datagram in select(data, '#MRZ')])
      data = b''.join(select(self.kmall, '#IIP', '#IOP', '#SVP') +
                      [water_column(datagram, version=water) for datagram in select(self.kmall, '#MRZ')])
      for output, written in self.outputs(data, 'line.kmwcd'):
        with self.subTest(output=output, water=water):
          self.assertEqual(select(written, '#MWC'), select(data, '#MWC'))


if __name__ == '__main__':
  unittest.main()
