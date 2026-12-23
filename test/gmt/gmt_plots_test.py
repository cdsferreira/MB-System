#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of the GMT modules mbswath and mbcontour of the build. They need the program gmt."""

import base64
import glob
import lzma
import os
import re
import shutil
import struct
import subprocess
import tempfile
import unittest


def datagrams(data, kind):
  """The start and size of each datagram of a kind in KMALL data."""
  start = 0
  while start < len(data):
    size, name = struct.unpack_from('<I4s', data, start)
    if name == kind:
      yield start, size
    start += size


def lines(plot):
  """The straight pieces of the lines in a PostScript plot, x1 y1 x2 y2, without the frame."""
  pieces = []
  x = y = 0
  for command in re.finditer(r'^(?:N )?(-?\d+) (-?\d+) ([MD])$', plot, re.M):
    dx, dy = int(command[1]), int(command[2])
    if command[3] == 'M':
      x, y = dx, dy
    else:
      if abs(dx) + abs(dy) < 7200:
        pieces.append((x, y, x + dx, y + dy))
      x += dx
      y += dy
  return pieces


def image(plot):
  """The rows of the image in a PostScript plot, with the color of each pixel."""
  colors = re.sub(r'\s', '', re.search(r'/Indexed /DeviceRGB \d+ <([0-9A-Fa-f\s]+)>', plot)[1])
  colors = [colors[i:i + 6].upper() for i in range(0, len(colors), 6)]
  found = re.search(r'/Width (\d+) /Height (\d+) /BitsPerComponent (\d+).*?>> image\s(.*?)~>', plot, re.S)
  width, height, bits = [int(v) for v in found.groups()[:3]]
  data = base64.a85decode(re.sub(r'\s', '', found[4]))
  size = (width * bits + 7) // 8
  return [[colors[data[row * size + x * bits // 8] >> (8 - bits - x * bits % 8) & ((1 << bits) - 1)]
           for x in range(width)] for row in range(height)]


@unittest.skipUnless(shutil.which('gmt'), 'the program gmt is not in the PATH')
class GmtPlotsTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    tmp = tempfile.TemporaryDirectory()
    cls.addClassCleanup(tmp.cleanup)
    cls.dir = tmp.name
    cls.testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'utilities', 'testdata')
    modules = [name for name in glob.glob(os.path.abspath('../../src/gmt/mbsystem.*'))
               if name.endswith(('.so', '.dylib', '.dll'))]
    assert modules, 'no GMT modules in the build'
    # the file gmt.conf in the current directory goes before the one of the user
    with open(os.path.join(cls.dir, 'gmt.conf'), 'w') as f:
      f.write('GMT_CUSTOM_LIBS = %s\n' % min(modules, key=len))
    cls.programs = os.path.abspath('../../src/utilities')

  def run_program(self, *args):
    """Runs a program with those of the build first in the PATH and returns what it prints."""
    env = dict(os.environ, GMT_USERDIR=self.dir, PATH=self.programs + os.pathsep + os.environ.get('PATH', ''))
    process = subprocess.run(args, cwd=self.dir, env=env, capture_output=True)
    if process.returncode:
      raise AssertionError('%s failed (%d): %s' % (' '.join(args), process.returncode, process.stderr[-1000:]))
    return process.stdout.decode('latin-1')

  def two_swaths(self):
    """Makes the file two.mb261: two pings of an EM304 (NOAA Ship Okeanos Explorer, survey EX2101), each with two
    swaths of 800 beams. The last sounding of the first swath and the first one of the second swath are good, and
    the last one of the first swath, near the southern edge, is 250 m less deep than all others."""
    with lzma.open(os.path.join(self.testdata, 'mb261', 'EX2101_0351_cut.kmall.xz')) as f:
      data = bytearray(f.read())
    for number, (start, _) in enumerate(datagrams(data, b'#MRZ')):
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      info_size, = struct.unpack_from('<H', data, info)
      sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
      receiver = info + info_size + sectors * sector_size
      receiver_size, soundings, _, size = struct.unpack_from('<4H', data, receiver)
      _, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
      sounding = receiver + receiver_size + classes * class_size
      if number % 2 == 0:
        sounding += (soundings - 1) * size
        struct.pack_into('<f', data, sounding + 96, 650.0)
      data[sounding + 3] = 0  # detection type: normal
    with open(os.path.join(self.dir, 'two.kmall'), 'wb') as f:
      f.write(data)
    self.run_program('mbpreprocess', '--input=two.kmall', '--format=261')
    depths = [float(v) for v in self.run_program('mblist', '-F261', '-Itwo.mb261', '-MA', '-Oz').split()]
    self.assertEqual(len([depth for depth in depths if depth < 800.0]), 2)

  def testMbswathTwoSwaths(self):
    """mbswath draws the last sounding of a swath as wide as the others, not toward the next swath of the ping."""
    self.two_swaths()
    with open(os.path.join(self.dir, 'depth.cpt'), 'w') as f:
      f.write('600 255/0/0 800 255/0/0\n800 0/0/255 1000 0/0/255\n')
    plot = self.run_program('gmt', 'mbswath', '-Itwo.mb261', '-F261', '-Z1', '-Cdepth.cpt', '-E50', '-p1', '-JX6i/6i',
                            '-R-78.665/-78.658/28.495/28.55', '-B0', '-P', '--PS_IMAGE_COMPRESS=none')
    rows = image(plot)
    self.assertGreater(len([row for row in rows if '0000FF' in row]), 200)
    shallow = [i for i, row in enumerate(rows) if 'FF0000' in row]
    self.assertGreater(len(shallow), 0)
    self.assertLess(len(shallow), 5)

  def testMbcontourTwoSwaths(self):
    """mbcontour draws no contour between the last sounding of a swath and the first one of the next swath."""
    self.two_swaths()
    plot = self.run_program('gmt', 'mbcontour', '-Itwo.mb261', '-F261', '-Z0', '-A800/100000/90/0.01/0.1', '-p1',
                            '-JX6i/6i', '-R-78.665/-78.658/28.495/28.55', '-B0', '-P')
    pieces = lines(plot)
    self.assertGreater(len(pieces), 0)
    for piece in pieces:
      self.assertLess(max(piece[1], piece[3]), 1000)

  def testMbcontourTriangles(self):
    """mbcontour -Z1 draws the contours of all pings, each once, however many pings it takes at a time. The file
    has three pings of an EM120 (RVIB Nathaniel B. Palmer, survey NBP1403)."""
    name = 'nbp1403-filtered-em120.mb56'
    shutil.copy(os.path.join(self.testdata, 'mb56', name), self.dir)

    def contours(*options):
      return set(lines(self.run_program('gmt', 'mbcontour', '-I' + name, '-F56', '-Z1', '-A20/100000/90/0.01/0.1', '-p1',
                                        '-JX6i/6i', '-R-150.02/-149.98/-58.04/-57.96', '-B0', '-P', *options)))
    all_pings = contours()
    self.assertGreater(len(all_pings), 400)
    self.assertEqual(contours('-N3'), all_pings)
    first_two = contours('-e2014/4/6/10/3/35')
    two_at_a_time = contours('-N2')
    self.assertGreater(len(first_two), 400)
    self.assertLess(first_two, two_at_a_time)
    self.assertGreater(len(two_at_a_time - first_two), 300)


if __name__ == '__main__':
  unittest.main()
