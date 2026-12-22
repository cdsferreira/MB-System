#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of the beam flags of KMALL (format 261) data.

MB-System stores the beam flag of a sounding in two bytes that are padding in the sonar's own
files: a 1 and the flag. In a file from the sonar these bytes can hold any value. The test file
has two dual swath pings of an EM304 (NOAA Ship Okeanos Explorer, survey EX2101) with all
datagrams as logged; 17 of its valid soundings have a 1 in the first padding byte. The flags
must follow the sonar's detection type until MB-System has written the data, and then be kept.
"""

import lzma
import os
import struct
import subprocess
import tempfile
import unittest

NULL = 0x01
# flagged by hand, by the two filters, as multipick, as interpolated and by the sonar, and not flagged
FLAGS = (0x05, 0x09, 0x11, 0x21, 0x41, 0x81, 0x00)


def datagrams(data):
  """Type, start and size of each datagram."""
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    yield kind, start, size
    start += size


def soundings(data):
  """Start of each sounding, by ping and beam number (the second swath's beams follow the first swath's)."""
  starts = {}
  beams = {}
  for kind, start, _ in datagrams(data):
    if kind != b'#MRZ':
      continue
    common = start + 24
    size, ping = struct.unpack_from('<2H', data, common)
    info = common + size
    size, = struct.unpack_from('<H', data, info)
    sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
    receiver = info + size + sectors * sector_size
    size, main, _, sounding_size = struct.unpack_from('<4H', data, receiver)
    extra, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
    first = receiver + size + classes * class_size
    for i in range(main + extra):
      beam = beams.get(ping, 0)
      starts[ping, beam] = first + i * sounding_size
      beams[ping] = beam + 1
  return starts


class KmallFlagsTest(unittest.TestCase):

  def setUp(self):
    tmp = tempfile.TemporaryDirectory()
    self.addCleanup(tmp.cleanup)
    self.tmp = tmp.name
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261', 'EX2101_0351_cut.kmall.xz')
    with lzma.open(path) as f:
      self.raw = f.read()
    starts = soundings(self.raw)
    self.assertEqual(len(starts), 3200)
    self.assertEqual(sum(self.raw[s + 10] == 1 for s in starts.values()), 17)
    # detection type 2: no valid detection
    self.sonar = {beam: NULL if self.raw[s + 3] == 2 else 0 for beam, s in starts.items()}
    self.assertEqual(sum(self.sonar.values()), 48)

  def write(self, name, data):
    with open(os.path.join(self.tmp, name), 'wb') as f:
      f.write(data)

  def run_program(self, program, *args):
    return subprocess.run([os.path.abspath('../../src/utilities/' + program), *args], cwd=self.tmp,
                          check=True, capture_output=True, text=True).stdout

  def check_flags(self, name, expected):
    rows = [line.split() for line in self.run_program('mblist', '-F261', '-I', name, '-MA', '-ON#F').splitlines()]
    flags = {(int(ping), int(beam)): int(flag) & 0xff for ping, beam, flag in rows}
    self.assertEqual(sorted(flags), sorted(expected))
    wrong = {beam: (flags[beam], expected[beam]) for beam in flags if flags[beam] != expected[beam]}
    self.assertEqual(wrong, {}, 'wrong flags in %s: {(ping, beam): (read, expected)}' % name)

  def testSonarFile(self):
    self.write('line.kmall', self.raw)
    self.check_flags('line.kmall', self.sonar)

  def testPreprocessedFile(self):
    self.write('line.kmall', self.raw)
    self.run_program('mbpreprocess', '--input=line.kmall', '--format=261')
    self.check_flags('line.mb261', self.sonar)

  def testFlagsAreKept(self):
    """Flags set in a file written by MB-System stay as they are, also if the sonar's file had no installation
    datagram, so that MB-System's file has none and no #XMB datagram either."""
    no_installation = b''.join(self.raw[start:start + size] for kind, start, size in datagrams(self.raw)
                               if kind != b'#IIP')
    for name, data in (('line', self.raw), ('noiip', no_installation)):
      with self.subTest(name=name):
        self.write(name + '.kmall', data)
        self.run_program('mbpreprocess', '--input=' + name + '.kmall', '--format=261')
        with open(os.path.join(self.tmp, name + '.mb261'), 'rb') as f:
          data = bytearray(f.read())
        flags = dict(self.sonar)
        for i, (beam, start) in enumerate(soundings(data).items()):
          self.assertEqual(data[start + 10], 1)
          if flags[beam] != NULL:
            flags[beam] = data[start + 11] = FLAGS[i % len(FLAGS)]
        self.write(name + '.mb261', data)
        self.check_flags(name + '.mb261', flags)
        self.run_program('mbset', '-F261', '-I', name + '.mb261', '-PDRAFTMODE:1', '-PDRAFTOFFSET:0.0')
        self.run_program('mbprocess', '-F261', '-I', name + '.mb261')
        self.check_flags(name + 'p.mb261', flags)
        self.run_program('mbcopy', '-F261/261', '-I', name + 'p.mb261', '-O', 'copy.mb261')
        self.check_flags('copy.mb261', flags)
        self.run_program('mbpreprocess', '--input=copy.mb261', '--format=261')
        self.check_flags('copyr.mb261', flags)


if __name__ == '__main__':
  unittest.main()
