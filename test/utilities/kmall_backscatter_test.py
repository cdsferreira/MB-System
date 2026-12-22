#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of KMALL (format 261) beam amplitude and sidescan read back through MBIO.

A synthetic dual-swath line (test/python/synth_kmall.py, seabed=True) gives every
sounding the level bs_level(beam) as its reflectivity and as all of its seabed image
samples. mbpreprocess makes the format 261 file and its sidescan; mblist lists them.
In fan 0, beam 3 is an extra detection and beam 4 is rejected; both keep their seabed
image samples, as a sonar stores them, so the samples of the beams after them must
still be taken from their own place in the sample array.

The place of the sidescan is tested with two real dual swath pings of an EM304.
"""

import bisect
import lzma
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'python'))
import synth_kmall as S  # noqa: E402


def split_fans(rows):
  """Split one ping's rows (acrosstrack, value) into fans: acrosstrack restarts at each fan."""
  fans = [[]]
  for row in rows:
    if fans[-1] and row[0] < fans[-1][-1][0]:
      fans.append([])
    fans[-1].append(row)
  return fans


class KmallBackscatterTest(unittest.TestCase):

  @classmethod
  def setUpClass(cls):
    cls.tmp = tempfile.TemporaryDirectory()
    kmall, _ = S.write_line(cls.tmp.name, seabed=True)
    cls.mb261 = kmall[:-len('.kmall')] + '.mb261'
    subprocess.run([os.path.abspath('../../src/utilities/mbpreprocess'), '--input=' + kmall, '--format=261'],
                   cwd=cls.tmp.name, check=True, capture_output=True)

  @classmethod
  def tearDownClass(cls):
    cls.tmp.cleanup()

  def pings(self, mode, fields):
    """Rows of mblist output per ping time: list of (acrosstrack, value) per fan."""
    out = subprocess.run(['../../src/utilities/mblist', '-I', self.mb261, '-F261', mode, '-O' + fields],
                         check=True, capture_output=True, text=True).stdout
    rows = {}
    for line in out.splitlines():
      t, x, v = line.split()
      rows.setdefault(t, []).append((float(x), float(v)))
    return {t: split_fans(r) for t, r in rows.items()}

  def beams(self):
    """Expected usable beams per fan: (acrosstrack, level)."""
    return self.pings('-MA', 'UDB')

  def testBeamAmplitude(self):
    pings = self.beams()
    self.assertEqual(len(pings), S.NPINGS)
    levels = [S.bs_level(b) for b in range(S.NBEAMS)]
    for fans in pings.values():
      self.assertEqual(len(fans), 2)
      # fan 0 without the extra detection and the rejected beam
      self.assertEqual([v for _, v in fans[0]],
                       [levels[b] for b in range(S.NBEAMS) if b not in (S.EXTRA, S.REJECTED)])
      self.assertEqual([v for _, v in fans[1]], levels)

  def testSidescanLevels(self):
    """Each fan's sidescan strip holds its usable beams' levels, and means of two neighbouring
    usable beams where their seabed image samples meet; nothing from the flagged beams."""
    beams = self.beams()
    pixels = self.pings('-NA', 'Udb')
    self.assertEqual(sorted(pixels), sorted(beams))
    for t, fans in beams.items():
      strips = pixels[t]
      self.assertEqual(len(strips), 2)
      for fan, strip in zip(fans, strips):
        levels = [v for _, v in fan]
        allowed = set(round(v, 2) for v in levels)
        allowed |= set(round(0.5 * (u + v), 2) for u, v in zip(levels, levels[1:]))
        found = set(round(v, 2) for _, v in strip)
        self.assertTrue(found <= allowed, 'ping %s: unexpected levels %s' % (t, sorted(found - allowed)))
        self.assertTrue(set(round(v, 2) for v in levels) <= found,
                        'ping %s: beam levels missing from the sidescan: %s' % (t, sorted(set(levels) - found)))

  def testSidescanBetweenBeams(self):
    """Every sidescan pixel lies within the levels of the beams on either side of it."""
    beams = self.beams()
    pixels = self.pings('-NA', 'Udb')
    for t, fans in beams.items():
      for fan, strip in zip(fans, pixels[t]):
        for x, v in strip:
          left = [b for b in fan if b[0] <= x]
          right = [b for b in fan if b[0] >= x]
          near = ([left[-1]] if left else []) + ([right[0]] if right else [])
          lo, hi = min(b[1] for b in near), max(b[1] for b in near)
          self.assertTrue(lo - 0.01 <= v <= hi + 0.01,
                          'ping %s, pixel at %.1f m: %.3f dB outside %.3f..%.3f' % (t, x, v, lo, hi))

  def testSidescanRecalculatedAfterReduction(self):
    """Sidescan made anew from the seabed image samples is reduced, whatever was done to the one before;
    the beam amplitudes, reduced already, are kept."""
    def run(*args):
      return subprocess.run([os.path.abspath('../../src/utilities/' + args[0])] + list(args[1:]), cwd=tmp,
                            check=True, capture_output=True, text=True).stdout

    def process(name, *parameters):
      run('mbset', '-F261', '-I', name, '-PBSLEVELMODE:1', *['-P' + p for p in parameters])
      run('mbprocess', '-F261', '-I', name)

    def sidescan(name):
      return [[float(v) for v in line.split()]
              for line in run('mblist', '-I', name, '-F261', '-NA', '-OUdb').splitlines()]

    def radiometry(name):
      return [line.split('\t')[4:7] for line in run('mblist', '-I', name, '-F261', '-D6').splitlines()]

    # whether the sonar's gain holds its angle model, and whether the model is removed
    for applied, lambert in ((0, 0), (0, 1), (1, 0), (1, 1)):
      with self.subTest(applied=applied, lambert=lambert):
        tmp = os.path.join(self.tmp.name, 'recalculated%d%d' % (applied, lambert))
        os.mkdir(tmp)
        kmall, _ = S.write_line(tmp, seabed=True, installation=True, lamberts_law=applied)
        run('mbpreprocess', '--input=' + kmall, '--format=261')
        for name in ('once', 'twice'):
          shutil.copy(kmall[:-len('.kmall')] + '.mb261', os.path.join(tmp, name + '.mb261'))
        option = 'BSLEVELLAMBERT:%d' % lambert
        process('once.mb261', 'SSRECALCMODE:1', option)
        process('twice.mb261', option)
        process('twicep.mb261', 'SSRECALCMODE:1', option)
        original, once, twice = (sidescan(name) for name in ('once.mb261', 'oncep.mb261', 'twicepp.mb261'))
        self.assertGreater(max(abs(new[2] - old[2]) for new, old in zip(once, original)), 1.0)
        self.assertEqual(len(twice), len(once))
        for new, expected in zip(twice, once):
          for a, b in zip(new, expected):
            self.assertAlmostEqual(a, b, delta=0.02)
        self.assertEqual(radiometry('twicepp.mb261'), radiometry('twicep.mb261'))
        self.assertEqual({tuple(row[1:]) for row in radiometry('twicepp.mb261')}, {('71', '71')})


class KmallSidescanPlaceTest(unittest.TestCase):
  """All sidescan of a ping is listed with the position and heading of its first swath. The data are two pings
  of an EM304 on NOAA Ship Okeanos Explorer (cruise EX2101, public domain; whole datagrams copied unchanged from
  the original file). The ship sails 0.3 m between the two swaths of a ping."""

  @classmethod
  def setUpClass(cls):
    cls.tmp = tempfile.TemporaryDirectory()
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    with lzma.open(os.path.join(testdata, 'mb261', 'EX2101_0351_cut.kmall.xz')) as f:
      with open(os.path.join(cls.tmp.name, 'line.kmall'), 'wb') as g:
        g.write(f.read())
    cls.run_program('mbpreprocess', '--input=line.kmall', '--format=261')
    cls.run_program('mbset', '-F261', '-I', 'line.mb261', '-PSSRECALCMODE:1')
    cls.run_program('mbprocess', '-F261', '-I', 'line.mb261')

  @classmethod
  def tearDownClass(cls):
    cls.tmp.cleanup()

  @classmethod
  def run_program(cls, name, *args):
    return subprocess.run([os.path.abspath('../../src/utilities/' + name)] + list(args), cwd=cls.tmp.name,
                          check=True, capture_output=True, text=True).stdout

  def distances(self, name, mode, number_per_swath):
    """Acrosstrack and alongtrack distances of the beams or pixels by ping and swath, sorted acrosstrack."""
    distances = {}
    for line in self.run_program('mblist', '-F261', '-I', name, mode, '-ON#DE').splitlines():
      ping, number, across, along = (float(value) for value in line.split())
      distances.setdefault((int(ping), int(number) // number_per_swath), []).append((across, along))
    return {key: sorted(values) for key, values in distances.items()}

  def testEachSwath(self):
    """The pixels of each swath, made by mbpreprocess or anew by mbprocess, lie beside its soundings."""
    for name in ('line.mb261', 'linep.mb261'):
      soundings, pixels = self.distances(name, '-MA', 800), self.distances(name, '-NA', 1024)
      self.assertEqual(sorted(soundings), [(507, 0), (507, 1), (508, 0), (508, 1)])
      self.assertEqual(sorted(pixels), sorted(soundings))
      for key, line in soundings.items():
        if name == 'line.mb261' and key[0] == 507:
          continue  # older than the motion data: mbpreprocess gives both swaths of this ping the same position
        with self.subTest(file=name, ping=key[0], swath=key[1]):
          differences = []
          for across, along in pixels[key]:
            i = bisect.bisect(line, (across,))
            if 0 < i < len(line) and line[i][0] > line[i - 1][0]:
              (across1, along1), (across2, along2) = line[i - 1], line[i]
              differences.append(along - along1 - (along2 - along1) * (across - across1) / (across2 - across1))
          self.assertGreater(len(differences), 900)
          self.assertLess(abs(statistics.median(differences)), 0.1)


if __name__ == '__main__':
  unittest.main()
