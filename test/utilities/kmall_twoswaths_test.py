#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of the programs with KMALL (format 261) pings that hold two swaths.

Sonars such as the EM304 can record two swaths with each ping. MB-System reads both as one
ping: the beam numbers run from port to starboard through the first swath, and then through
the second one. The test file has two such pings of an EM304 (NOAA Ship Okeanos Explorer,
survey EX2101) with 800 beams in each swath.
"""

import lzma
import math
import os
import re
import shutil
import struct
import subprocess
import tempfile
import unittest

BEAMS = 800


def run(*args, cwd, check=True):
  """Runs a program of the build and returns what it prints. The programs that it starts are also those of the build."""
  programs = os.path.abspath('../../src/utilities')
  env = dict(os.environ, PATH=programs + os.pathsep + os.environ.get('PATH', ''))
  process = subprocess.run([os.path.join(programs, args[0])] + list(args[1:]), cwd=cwd, env=env,
                           capture_output=True, text=True, errors='replace')
  if check and process.returncode:
    raise AssertionError('%s failed (%d): %s' % (' '.join(args), process.returncode, process.stderr[-1000:]))
  return process.stdout


def other_order(data):
  """A KMALL file in which the soundings of each swath run from starboard to port, as those of a sonar that is mounted
  the other way round. Their seabed image samples follow in the same order."""
  copy = bytearray(data)
  start = 0
  while start < len(data):
    size, kind = struct.unpack_from('<I4s', data, start)
    if kind == b'#MRZ':
      info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
      info_size, = struct.unpack_from('<H', data, info)
      sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
      receiver = info + info_size + sectors * sector_size
      receiver_size, main, _, length = struct.unpack_from('<4H', data, receiver)
      extra, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
      first = receiver + receiver_size + classes * class_size
      end = first + (main + extra) * length
      soundings = []
      for i in range(main + extra):
        sounding = bytes(data[first + i * length:first + (i + 1) * length])
        samples = 2 * struct.unpack_from('<H', sounding, 118)[0]
        soundings.append((sounding, bytes(data[end:end + samples])))
        end += samples
      soundings[:main] = reversed(soundings[:main])
      # each sounding begins with its number
      copy[first:end] = b''.join([struct.pack('<H', i) + sounding[2:] for i, (sounding, _) in enumerate(soundings)] +
                                 [samples for _, samples in soundings])
    start += size
  return bytes(copy)


class KmallTwoSwathsTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    tmp = tempfile.TemporaryDirectory()
    cls.addClassCleanup(tmp.cleanup)
    cls.dir = tmp.name
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    with lzma.open(os.path.join(testdata, 'EX2101_0351_cut.kmall.xz')) as f, \
         open(os.path.join(cls.dir, 'raw.kmall'), 'wb') as g:
      g.write(f.read())
    run('mbpreprocess', '--input=raw.kmall', '--format=261', cwd=cls.dir)
    # soundings by swath (time of the ping, number of the swath), each with beam number, distance across and depth
    cls.swaths = {}
    for time, beam, distance, depth in cls.beams('raw.mb261', 'M#Dz'):
      cls.swaths.setdefault((round(time, 3), int(beam) // BEAMS), []).append((int(beam), distance, depth))

  @classmethod
  def beams(cls, name, fields):
    """Rows of mblist for the beams of a file."""
    text = run('mblist', '-F261', '-I' + name, '-MA', '-O' + fields, cwd=cls.dir)
    return [[float(v) for v in line.split()] for line in text.splitlines()]

  def edits(self, *args, name='raw.mb261'):
    """The beams that a program flags in a preprocessed file: time of the ping and beam number."""
    esf = os.path.join(self.dir, name + '.esf')
    if os.path.exists(esf):
      os.remove(esf)
    run(args[0], '--format=261', '--input=' + name, *args[1:], cwd=self.dir)
    text = run('mbdumpesf', '-I' + name + '.esf', cwd=self.dir)
    return {(round(float(time), 3), int(beam)) for time, beam in re.findall(r' time: (\S+) .*? beam:(\d+) ', text)}

  def mosaic(self, names, *options):
    """The values in the cells of a mosaic of files, None in cells without data."""
    with open(os.path.join(self.dir, 'files.mb-1'), 'w') as f:
      f.write(''.join(name + ' 261 1.0\n' for name in names))
    run('mbmosaic', '--input=files.mb-1', '--output=mosaic', '--grid-format=4', '--bounds=-78.666/-78.657/28.499/28.545',
        *options, cwd=self.dir)
    with open(os.path.join(self.dir, 'mosaic.asc')) as f:
      lines = f.read().split('\n')
    self.assertEqual(lines[5].split()[0], 'nodata_value')
    return [None if value == lines[5].split()[1] else float(value) for line in lines[6:] for value in line.split()]

  def single_swaths(self, name='raw.mb261'):
    """Makes four files, each with the soundings and pixels of one swath of one ping. The soundings of the others are
    flagged, and their pixels have no value."""
    with open(os.path.join(self.dir, name), 'rb') as f:
      data = f.read()
    beams = self.beams(name, 'M#z')
    times = sorted({time for time, _, _ in beams})
    names = []
    for number in range(4):
      copy = bytearray(data)
      start = ping = 0
      while start < len(copy):
        size, kind = struct.unpack_from('<I4s', copy, start)
        if kind == b'#XMS':
          half = struct.unpack_from('<i', copy, start + 28)[0] // 2
          for swath in range(2):
            if 2 * ping + swath != number:
              struct.pack_into('<%df' % half, copy, start + 64 + 4 * swath * half, *[-1.0e9] * half)
          ping += 1
        start += size
      name = 'swath%d.mb261' % number
      with open(os.path.join(self.dir, name), 'wb') as f:
        f.write(copy)
      others = [(time, int(beam)) for time, beam, _ in beams if 2 * times.index(time) + beam // BEAMS != number]
      with open(os.path.join(self.dir, name + '.esf'), 'wb') as f:
        f.write(b'ESFVERSION03\nESF Mode: 0\n'.ljust(1024, b'\0'))
        f.write(b''.join(struct.pack('>dii', time, beam, 1) for time, beam in others))
      run('mbset', '-F261', '-I' + name, '-PEDITSAVEFILE:' + name + '.esf', '-PEDITSAVEMODE:1', cwd=self.dir)
      run('mbprocess', '-F261', '-I' + name, '-P', cwd=self.dir)
      names.append('swath%dp.mb261' % number)
      if os.path.exists(os.path.join(self.dir, names[-1] + '.par')):
        os.remove(os.path.join(self.dir, names[-1] + '.par'))
      self.assertEqual(len(self.beams(names[-1], 'M#z')), len(beams) - len(others))
    return names

  def compare_mosaics(self, *options, name='raw.mb261'):
    """Compares a mosaic of the file with one of the same swaths in files of their own. A single cell can differ,
    because the edge of a pixel can lie at its center."""
    cells = list(zip(self.mosaic([name], *options), self.mosaic(self.single_swaths(name), *options)))
    self.assertGreater(len([cell for cell in cells if cell != (None, None)]), 300)
    self.assertLess(len([cell for cell in cells if cell[0] != cell[1] and (None in cell or abs(cell[0] - cell[1]) > 0.01)]),
                    3)

  def processed(self, name, parameters):
    """Processes a copy of a file: the depth and the amplitude of each beam, and the value of each sidescan pixel."""
    shutil.copy(os.path.join(self.dir, name), os.path.join(self.dir, 'copy.mb261'))
    if os.path.exists(os.path.join(self.dir, 'copy.mb261.par')):
      os.remove(os.path.join(self.dir, 'copy.mb261.par'))
    run('mbset', '-F261', '-Icopy.mb261', *['-P' + parameter for parameter in parameters], cwd=self.dir)
    run('mbprocess', '-F261', '-Icopy.mb261', '-P', cwd=self.dir)
    depths, amplitudes = [{(row[0], row[1]): row[2] for row in self.beams('copyp.mb261', 'M#' + field)} for field in 'zB']
    rows = [line.split() for line in run('mblist', '-F261', '-Icopyp.mb261', '-NA', '-OM#b', cwd=self.dir).splitlines()]
    return depths, amplitudes, {(float(time), float(pixel)): float(value) for time, pixel, value in rows}

  def compare_processed(self, parameters):
    """Compares the file after mbprocess with the same swaths in files of their own."""
    files = [self.processed(name, parameters) for name in self.single_swaths()]
    for kind, values in enumerate(self.processed('raw.mb261', parameters)):
      swaths = {key: value for file in files for key, value in file[kind].items()}
      self.assertEqual(sorted(swaths), sorted(values))
      for key, value in values.items():
        self.assertAlmostEqual(value, swaths[key], delta=0.005, msg=('depth', 'amplitude', 'pixel')[kind])

  def compare_tables(self, parameters):
    """Compares the tables of mbbackangle for the file with those of the same swaths in files of their own."""
    shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'file.mb261'))
    if os.path.exists(os.path.join(self.dir, 'file.mb261.par')):
      os.remove(os.path.join(self.dir, 'file.mb261.par'))
    names = self.single_swaths()
    if parameters:
      for name in names + ['file.mb261']:
        run('mbset', '-F261', '-I' + name, *['-P' + parameter for parameter in parameters], cwd=self.dir)
    with open(os.path.join(self.dir, 'files.mb-1'), 'w') as f:
      f.write(''.join(name + ' 261 1.0\n' for name in names))
    run('mbbackangle', '-F-1', '-Ifiles.mb-1', '-A1', '-A2', '-Q', cwd=self.dir)
    run('mbbackangle', '-F261', '-Ifile.mb261', '-A1', '-A2', '-Q', cwd=self.dir)
    for suffix in '_tot.aga', '_tot.sga':
      tables = []
      for name in 'files.mb-1', 'file.mb261':
        with open(os.path.join(self.dir, name + suffix)) as f:
          tables.append([[float(value) for value in line.split()] for line in f if line.strip() and line[0] != '#'])
      self.assertGreater(len([row for row in tables[0] if row[1] != 0.0]), 50)
      for row1, row2 in zip(*tables):
        for value1, value2 in zip(row1, row2):
          self.assertAlmostEqual(value1, value2, delta=0.01, msg=suffix)

  def testSwaths(self):
    self.assertEqual(sorted(len(beams) for beams in self.swaths.values()), [779, 779, 795, 799])
    for beams in self.swaths.values():
      self.assertLess(beams[0][1], -2000.0)
      self.assertGreater(beams[-1][1], 2000.0)

  def testMbcleanRails(self):
    """mbclean -Q flags the soundings that lie nearer to the middle of their own swath than one before them."""
    expected = set()
    for (time, _), beams in self.swaths.items():
      for side in ([b for b in beams if b[1] >= 0.0], [b for b in reversed(beams) if b[1] < 0.0]):
        farthest = 0.0
        for beam, distance, _ in side:
          if abs(distance) <= farthest - 2.0:
            expected.add((time, beam))
          farthest = max(farthest, abs(distance))
    self.assertGreater(len(expected), 0)
    self.assertEqual(self.edits('mbclean', '-Q2'), expected)

  def make_other_order(self):
    """Makes the file other.mb261, in which the beams of each swath run from starboard to port."""
    with open(os.path.join(self.dir, 'raw.kmall'), 'rb') as f, open(os.path.join(self.dir, 'other.kmall'), 'wb') as g:
      g.write(other_order(f.read()))
    run('mbpreprocess', '--input=other.kmall', '--format=261', cwd=self.dir)

  def testMbcleanOtherOrder(self):
    """The same soundings are flagged if the beams run from starboard to port."""
    self.make_other_order()
    for option in ('-Q2', '-X25', '-U400'):
      edits = {(time, beam // BEAMS * BEAMS + BEAMS - 1 - beam % BEAMS) for time, beam in self.edits('mbclean', option)}
      self.assertGreater(len(edits), 0)
      self.assertEqual(self.edits('mbclean', option, name='other.mb261'), edits, msg=option)

  def testMbcleanOuterBeams(self):
    """mbclean -X flags the outer beams of both swaths."""
    expected = {(time, beam) for (time, _), beams in self.swaths.items() for beam, _, _ in beams
                if beam % BEAMS < 25 or beam % BEAMS >= BEAMS - 25}
    self.assertEqual(self.edits('mbclean', '-X25'), expected)

  def testMbcleanMinimumOfGoodBeams(self):
    """mbclean -U counts the good soundings on each side of each swath."""
    sides = {}
    for (time, swath), beams in self.swaths.items():
      for beam, distance, _ in beams:
        sides.setdefault((time, swath, distance >= 0.0), []).append((time, beam))
    counts = sorted(len(beams) for beams in sides.values())
    self.assertLess(counts[0], counts[-1])
    expected = {beam for beams in sides.values() if len(beams) < counts[-1] for beam in beams}
    self.assertEqual(self.edits('mbclean', '-U%d' % counts[-1]), expected)

  def testMbareacleanDensity(self):
    """mbareaclean -M keeps the soundings of a cell whose depths are nearest to the median."""
    depths = {(time, beam): depth for (time, _), beams in self.swaths.items() for beam, _, depth in beams}
    median = sorted(depths.values())[len(depths) // 2]
    # one cell holds all soundings, and no depth is outside the threshold
    flagged = self.edits('mbareaclean', '-S20000', '-M100/1/500')
    # a few more than 500 are left if several have the same depth
    self.assertTrue(500 <= len(depths) - len(flagged) < 510, len(depths) - len(flagged))
    # the program reads the .fbt file, whose depths are rounded
    kept = max(abs(depth - median) for beam, depth in depths.items() if beam not in flagged)
    self.assertLess(kept, min(abs(depths[beam] - median) for beam in flagged) + 0.05)

  def testMbareacleanBeamRange(self):
    """mbareaclean -N-30 flags only among the 30 outer beams at both edges of each swath."""
    outside = self.edits('mbareaclean', '-S20000', '-D1')
    expected = {(time, beam) for time, beam in outside if not 30 <= beam % BEAMS <= BEAMS - 30}
    self.assertGreater(len(expected), 0)
    self.assertEqual(self.edits('mbareaclean', '-S20000', '-D1', '-N-30'), expected)

  def testMbgetesfImplicitGood(self):
    """An edit file that marks all beams without an edit as good does not make empty beams good."""
    for mode in ('-M4', '-M6'):
      with self.subTest(mode=mode):
        shutil.copy(os.path.join(self.dir, 'raw.mb261'), os.path.join(self.dir, 'implicit.mb261'))
        run('mbgetesf', '-F261', '-Iimplicit.mb261', '-Oimplicit.mb261.esf', mode, cwd=self.dir)
        run('mbset', '-F261', '-Iimplicit.mb261', '-PEDITSAVEFILE:implicit.mb261.esf', '-PEDITSAVEMODE:1', cwd=self.dir)
        run('mbprocess', '-F261', '-Iimplicit.mb261', cwd=self.dir)
        self.assertEqual(self.beams('implicitp.mb261', 'M#DzF'), self.beams('raw.mb261', 'M#DzF'))

  def testMbvoxelcleanHeading(self):
    """mbvoxelclean places the soundings of each ping with the heading of that ping."""
    # the ship turns by 90 degrees between the pings, so that their swaths cross
    first, second = sorted({time for time, _ in self.swaths})
    with open(os.path.join(self.dir, 'heading.txt'), 'w') as f:
      f.write(''.join('%.3f %.1f\n' % row for row in (
          (first - 60.0, 88.0), (first + 2.0, 88.0), (second - 1.0, 178.0), (second + 60.0, 178.0))))
    shutil.copy(os.path.join(self.dir, 'raw.kmall'), os.path.join(self.dir, 'turned.kmall'))
    run('mbpreprocess', '--input=turned.kmall', '--format=261', '--heading-file=heading.txt',
        '--heading-file-format=1', cwd=self.dir)
    # a ping has fewer than 45 soundings within 100 m, both pings together have more
    run('mbvoxelclean', '--input=turned.mb261', '--format=261', '--voxel-size=100/2000', '--occupy-threshold=45',
        '--flag-empty', '--ignore-occupied', cwd=self.dir)
    text = run('mbdumpesf', '-Iturned.mb261.esf', cwd=self.dir)
    flagged = {(round(float(time), 3), int(beam)) for time, beam in re.findall(r' time: (\S+) .*? beam:(\d+) ', text)}
    outside = {(time, beam) for (time, _), beams in self.swaths.items() for beam, distance, _ in beams
               if abs(distance) > 300.0}
    self.assertEqual(outside - flagged, set())
    self.assertLess(len(flagged), 1.2 * len(outside))

  def testMbvoxelcleanTooManyVoxels(self):
    """mbvoxelclean says when the area has too many voxels, and keeps the edits of the file."""
    edits = self.edits('mbclean', '-X25')
    self.assertGreater(len(edits), 0)
    process = subprocess.run([os.path.abspath('../../src/utilities/mbvoxelclean'), '--input=raw.mb261', '--format=261'],
                             cwd=self.dir, capture_output=True, text=True, errors='replace')
    self.assertNotEqual(process.returncode, 0)
    self.assertIn('Too many voxels', process.stderr)
    text = run('mbdumpesf', '-Iraw.mb261.esf', cwd=self.dir)
    self.assertEqual({(round(float(time), 3), int(beam))
                      for time, beam in re.findall(r' time: (\S+) .*? beam:(\d+) ', text)}, edits)
    # the limits alone need no voxels
    limits = self.edits('mbvoxelclean', '--ignore-empty', '--acrosstrack-minimum=-300', '--acrosstrack-maximum=300')
    outside = {(time, beam) for (time, _), beams in self.swaths.items() for beam, distance, _ in beams
               if abs(distance) > 300.0}
    self.assertEqual(outside - limits, set())
    self.assertLess(len(limits), 1.2 * len(outside))

  def testMbvoxelcleanDatalist(self):
    """mbvoxelclean counts the soundings of each file on their own, also after another file in a datalist."""
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    shutil.copy(os.path.join(testdata, '0367_20240503_073513_EX2401_MB.snipped.kmall'),
                os.path.join(self.dir, 'other.kmall'))
    run('mbpreprocess', '--input=other.kmall', '--format=261', cwd=self.dir)
    with open(os.path.join(self.dir, 'datalist.mb-1'), 'w') as f:
      f.write('other.mb261 261\nraw.mb261 261\n')
    edits = []
    for source in ('--input=raw.mb261', '--format=261'), ('--input=datalist.mb-1', '--format=-1'):
      esf = os.path.join(self.dir, 'raw.mb261.esf')
      if os.path.exists(esf):
        os.remove(esf)
      run('mbvoxelclean', *source, '--voxel-size=200/2000', '--occupy-threshold=6', '--flag-empty',
          '--ignore-occupied', cwd=self.dir)
      edits.append(run('mbdumpesf', '-Iraw.mb261.esf', cwd=self.dir))
    self.assertGreater(edits[0].count('beam:'), 0)
    self.assertEqual(edits[0], edits[1])

  def testMbmosaicPixelWidth(self):
    """mbmosaic takes the width of the sidescan pixels from the pixels of a swath, not from those of two. In the second
    file the first swath of a ping has no pixels far to starboard, and the second one none far to port, so that the
    outermost pixels of the ping are in different swaths."""
    with open(os.path.join(self.dir, 'raw.mb261'), 'rb') as f:
      data = bytearray(f.read())
    start = 0
    while start < len(data):
      size, kind = struct.unpack_from('<I4s', data, start)
      if kind == b'#XMS':
        half = struct.unpack_from('<i', data, start + 28)[0] // 2
        struct.pack_into('<%df' % (half // 2), data, start + 64 + 4 * (half - half // 4), *[-1.0e9] * (half // 2))
      start += size
    with open(os.path.join(self.dir, 'edges.mb261'), 'wb') as f:
      f.write(data)
    for name in 'raw.mb261', 'edges.mb261':
      with self.subTest(name=name):
        self.compare_mosaics('--data-type=4', '--grid-spacing=3/3/meters!', name=name)

  def testMbmosaicAngles(self):
    """mbmosaic uses the right angles of the pixels of a second swath for the priorities."""
    self.compare_mosaics('--data-type=4', '--grid-spacing=20/20/meters!', '--priority-source=5', '--priority-range=1')

  def testMbmosaicSlopes(self):
    """mbmosaic takes the slope of the seafloor from the soundings of one swath."""
    self.compare_mosaics('--data-type=7', '--grid-spacing=5/5/meters!')

  def testMbmosaicSeafloorAngle(self):
    """The angles of mbmosaic -A6 are those against the seafloor: with a seafloor that is tilted by 20 degrees, deeper
    to starboard, they are 20 degrees larger than the angles against a flat seafloor on the starboard side, and 20
    degrees smaller on the port side."""
    with open(os.path.join(self.dir, 'raw.kmall'), 'rb') as f:
      data = bytearray(f.read())
    start = 0
    while start < len(data):
      size, kind = struct.unpack_from('<I4s', data, start)
      if kind == b'#MRZ':
        info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
        info_size, = struct.unpack_from('<H', data, info)
        sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
        receiver = info + info_size + sectors * sector_size
        receiver_size, number, _, length = struct.unpack_from('<4H', data, receiver)
        _, classes, class_size = struct.unpack_from('<3H', data, receiver + 26)
        for i in range(number):
          sounding = receiver + receiver_size + classes * class_size + i * length
          across, = struct.unpack_from('<f', data, sounding + 100)
          struct.pack_into('<f', data, sounding + 96, 900.0 + across * math.tan(math.radians(20.0)))
      start += size
    with open(os.path.join(self.dir, 'tilted.kmall'), 'wb') as f:
      f.write(data)
    run('mbpreprocess', '--input=tilted.kmall', '--format=261', cwd=self.dir)
    flat, seafloor = [self.mosaic(['tilted.mb261'], '--data-type=%d' % kind, '--grid-spacing=20/20/meters!') for kind in (5, 6)]
    # the ship sails to the east, and the first cells are those in the north, the port side
    differences = [b - a for a, b in zip(flat, seafloor) if a is not None and a > 25.0]
    self.assertGreater(len(differences), 200)
    port, starboard = differences[:100], differences[-100:]
    self.assertLess(max(abs(difference + 20.0) for difference in port), 1.0)
    self.assertLess(max(abs(difference - 20.0) for difference in starboard), 1.0)

  def testMbprocessCorrectionsByAngle(self):
    """mbprocess corrects depths, amplitudes and sidescan by angle with the depths and slopes of each swath."""
    with open(os.path.join(self.dir, 'static.txt'), 'w') as f:
      f.write(''.join('%d %.1f\n' % (angle, 0.1 * angle) for angle in range(-89, 90)))
    with open(os.path.join(self.dir, 'angles.aga'), 'w') as f:
      f.write('# table: 0\n# nping: 2\n# time:  2021/05/02 00:13:38.674714    1619914418.674714\n# nangles: 179\n')
      f.write(''.join('%.4f %.4f 0.0\n' % (angle, 0.1 * angle) for angle in range(-89, 90)) + '\n')
    corrections = ['STATICFILE:static.txt', 'STATICMODE:2']
    for kind in 'AMP', 'SS':
      corrections += [kind + 'CORR' + rest for rest in ('FILE:angles.aga', 'TYPE:0', 'SYMMETRY:0', 'ANGLE:0', 'SLOPE:1')]
    self.compare_processed(corrections)

  def testMbbackangleSlopes(self):
    """mbbackangle takes the slopes of the seafloor from the soundings of each swath."""
    self.compare_tables([])

  def testMbprocessLevels(self):
    """mbprocess reduces the backscatter of each swath with the depths, slopes and pixels of that swath."""
    for slope in 0, 1:
      with self.subTest(slope=slope):
        self.compare_processed(['BSLEVELMODE:1', 'BSLEVELBEAMWIDTH:1.0/1.0', 'BSLEVELSLOPE:%d' % slope])

  def testBeamPattern(self):
    """mbbackpattern and mbprocess use the beam pattern with the angles and pixels of each swath."""
    with open(os.path.join(self.dir, 'files.mb-1'), 'w') as f:
      f.write(''.join(name + ' 261 1.0\n' for name in self.single_swaths()))
    run('mbbackpattern', '-Ifiles.mb-1', '-Oswaths.bsp', '-Lkeep', '-N1', cwd=self.dir)
    run('mbbackpattern', '-F261', '-Iraw.mb261', '-Ofile.bsp', '-Lkeep', '-N1', cwd=self.dir)
    tables = []
    for name in 'swaths.bsp', 'file.bsp':
      with open(os.path.join(self.dir, name)) as f:
        tables.append([line for line in f if line.strip() and line[0] != '#'])
    self.assertGreater(len(tables[0]), 100)
    self.assertEqual(tables[0], tables[1])
    self.compare_processed(['BSPATTERNMODE:1', 'BSPATTERNFILE:swaths.bsp'])

  def testMbbackangleLevels(self):
    """mbbackangle reduces the backscatter of each swath with the depths, slopes and pixels of that swath."""
    self.compare_tables(['BSLEVELMODE:1', 'BSLEVELBEAMWIDTH:1.0/1.0', 'BSLEVELSLOPE:1'])

  def testAngleModelLevels(self):
    """The levels of the angle model (BSN and BSO) are those that the sonar used for each swath."""
    with open(os.path.join(self.dir, 'raw.mb261'), 'rb') as f:
      data = bytearray(f.read())
    levels = []
    start = 0
    while start < len(data):
      size, kind = struct.unpack_from('<I4s', data, start)
      if kind == b'#MRZ':
        info = start + 24 + struct.unpack_from('<H', data, start + 24)[0]
        info_size, = struct.unpack_from('<H', data, info)
        sectors, sector_size = struct.unpack_from('<2H', data, info + 92)
        receiver = info + info_size + sectors * sector_size
        levels.append(struct.unpack_from('<2f', data, receiver + 16))
        if len(levels) % 2:  # another BSN for the first swath of the ping in a second file
          struct.pack_into('<f', data, receiver + 16, levels[-1][0] + 5.0)
      start += size
    rows = [line.split() for line in run('mblist', '-F261', '-Iraw.mb261', '-D6', cwd=self.dir).splitlines()]
    self.assertEqual(len(rows), 4 * BEAMS)
    for i, row in enumerate(rows):
      for value, level in zip(row[14:16], levels[i // BEAMS]):
        self.assertAlmostEqual(float(value), level, delta=0.01)

    # the BSN of the first swath changes nothing in the second one
    with open(os.path.join(self.dir, 'changed.mb261'), 'wb') as f:
      f.write(data)
    parameters = ['BSLEVELMODE:1', 'BSLEVELBEAMWIDTH:1.0/1.0', 'BSLEVELLAMBERT:1']
    before, after = [self.processed(name, parameters) for name in ('raw.mb261', 'changed.mb261')]
    for kind, border in (1, BEAMS), (2, 1024):
      self.assertEqual(sorted(before[kind]), sorted(after[kind]))
      changes = [[abs(after[kind][key] - value) for key, value in before[kind].items() if (key[1] >= border) == second]
                 for second in (False, True)]
      self.assertGreater(max(changes[0]), 2.0)
      self.assertEqual(max(changes[1]), 0.0)

  def testSlopes(self):
    """The slopes and grazing angles of mblist come from the soundings of the same swath."""
    swaths = {}
    for time, beam, distance, depth, sonar, slope, flat, angle in self.beams('raw.mb261', 'M#DzcaGg'):
      swaths.setdefault((time, beam // BEAMS), []).append((distance, depth, slope))
      self.assertAlmostEqual(flat, math.degrees(math.atan(distance / (depth - sonar))), delta=0.01)
      self.assertAlmostEqual(angle, flat + slope, delta=0.01)
    self.assertEqual(len(swaths), 4)
    others = 0
    for swath in swaths.values():
      for (x0, z0, _), (x, z, slope), (x1, z1, _) in zip(swath, swath[1:], swath[2:]):
        slope0, slope1 = [(b - a) / d if d else 0.0 for a, b, d in ((z0, z, x - x0), (z, z1, x1 - x))]
        others += abs(slope - math.degrees(math.atan(slope0 + (x - x0) / (x1 - x0) * (slope1 - slope0)))) > 0.1
    self.assertLess(others, 150)  # of 3,144, where the distances do not grow from beam to beam

    # the depth of the seafloor below a pixel lies between those of the soundings on both sides of it
    rows = run('mblist', '-F261', '-Iraw.mb261', '-NA', '-Q', '-OM#bdcaGg', cwd=self.dir).splitlines()
    rows = [row for row in ([float(value) for value in line.split()] for line in rows) if row[2] > -1.0e8]
    self.assertGreater(len(rows), 3000)
    for time, pixel, _, distance, sonar, slope, flat, angle in rows:
      swath = swaths[time, pixel // 1024]
      depth = swath[0][1] if distance < swath[0][0] else swath[-1][1]
      for (x0, z0, _), (x1, z1, _) in zip(swath, swath[1:]):
        if x0 <= distance <= x1:
          depth = z0 + (distance - x0) / (x1 - x0) * (z1 - z0)
          break
      self.assertAlmostEqual(flat, math.degrees(math.atan(distance / (depth - sonar))), delta=0.05)
      self.assertAlmostEqual(angle, flat + slope, delta=0.01)

  def testSlopesOtherOrder(self):
    """The slopes and the corrections by angle are the same if the beams run from starboard to port."""
    self.make_other_order()
    with open(os.path.join(self.dir, 'angles.aga'), 'w') as f:
      f.write('# table: 0\n# nping: 2\n# time:  2021/05/02 00:13:38.674714    1619914418.674714\n# nangles: 179\n')
      f.write(''.join('%.4f %.4f 0.0\n' % (angle, 0.1 * angle) for angle in range(-89, 90)) + '\n')
    corrections = ['AMPCORR' + rest for rest in ('FILE:angles.aga', 'TYPE:0', 'SYMMETRY:0', 'ANGLE:0', 'SLOPE:1')]
    values = []
    for name in ('raw.mb261', 'other.mb261'):
      slopes = {(row[0], row[1]): row[2] for row in self.beams(name, 'M#a')}
      values.append((slopes, self.processed(name, corrections)[1]))
    for kind, limit in enumerate((0.1, 0.02)):
      differences = [abs(value - values[1][kind][time, beam // BEAMS * BEAMS + BEAMS - 1 - beam % BEAMS])
                     for (time, beam), value in values[0][kind].items()]
      self.assertEqual(len(differences), 3152)
      # a few beams differ, where the distances do not grow from beam to beam
      self.assertLess(len([difference for difference in differences if difference > limit]), 10)


if __name__ == '__main__':
  unittest.main()
