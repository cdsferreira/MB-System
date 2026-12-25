#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbpreprocess command line app."""

import math
import os
import re
import shutil
import struct
import subprocess
import tempfile
import unittest


class MbpreprocessTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbpreprocess'

  def testNoArgs(self):
    cmd = [self.cmd]
    raised = False
    try:
      subprocess.check_output(cmd, stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(3, e.returncode)
      self.assertIn(b'MBIO Error returned from function', e.output)
      self.assertIn(b'Illegal format identifier', e.output)
      self.assertIn(b'Multibeam File <> not initialized for reading', e.output)
    self.assertTrue(raised)

  def testHelp(self):
    cmd = [self.cmd, '--help']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('handles preprocessing of swath sonar data', output)
    self.assertIn('--platform-file=platform_file', output)
    self.assertIn('--kluge-fix-wissl-timestamps', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '--help', '--verbose', '--verbose']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('handles preprocessing of swath sonar data', output)
    self.assertIn('--platform-file=platform_file', output)
    self.assertIn('--kluge-fix-wissl-timestamps', output)

  def testOptions(self):
    # The usage text and the man page name the same options, and the man page describes each of them.
    usage = subprocess.check_output([self.cmd, '--help'], stderr=subprocess.STDOUT).decode()
    options = set(re.findall(r'^\t(--[\w-]+)', usage, re.M))
    name = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'man', 'man1', 'mbpreprocess.1')
    with open(name, encoding='latin-1') as f:
      synopsis, _, text = f.read().replace('\\-', '-').partition('.SH DESCRIPTION')
    self.assertEqual(options, set(re.findall(r'^\\fB(--[\w-]+)', synopsis, re.M)))
    described = re.findall(r'^\.TP\n(?:\.B |\\fB)(--[\w-]+)[^\n]*\n(?:\.br\n)?(?!\.TP|\.SH|\.br)', text, re.M)
    self.assertEqual(options, set(described))

  def CheckOldSimradToFormat57(self, src_dir, src_name, iformat, records, good_beams, flag_beams=(), flagged_beams=0):
    # Old Simrad formats (51, 53, 54) are written by mbpreprocess as format 57;
    # check that the conversion runs and that the output reads back fully
    # (see github issue #1626)
    cmd_dir = os.path.dirname(os.path.abspath(self.cmd))
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', src_dir)
    env = dict(os.environ)
    env['PATH'] = cmd_dir + os.pathsep + env.get('PATH', '')
    with tempfile.TemporaryDirectory() as tmpdir:
      shutil.copy(os.path.join(testdata, src_name), tmpdir)
      # optionally flag beams by hand in the copy: format 54 stores a flagged
      # beam as a negative depth (big-endian shorts from byte 80 of the
      # 1056-byte record)
      if flag_beams:
        with open(os.path.join(tmpdir, src_name), 'r+b') as f:
          for record, beam in flag_beams:
            f.seek(record * 1056 + 80 + 2 * beam)
            depth = struct.unpack('>h', f.read(2))[0]
            self.assertGreater(depth, 0)
            f.seek(-2, 1)
            f.write(struct.pack('>h', -depth))
      cmd = [os.path.abspath(self.cmd), '--input=' + src_name, '--format=%d' % iformat]
      subprocess.check_output(cmd, stderr=subprocess.STDOUT, cwd=tmpdir, env=env)

      ofile = os.path.splitext(src_name)[0] + '.mb57'
      self.assertTrue(os.path.exists(os.path.join(tmpdir, ofile)))
      cmd = [os.path.join(cmd_dir, 'mbinfo'), '-F57', '-I' + ofile]
      output = subprocess.check_output(cmd, stderr=subprocess.STDOUT, cwd=tmpdir, env=env, text=True)
      self.assertRegex(output, r'Number of Records: +%d\n' % records)
      self.assertRegex(output, r'Number of Good Beams: +%d ' % good_beams)
      # beams flagged in the source stay flagged
      self.assertRegex(output, r'Number of Flagged Beams: +%d ' % flagged_beams)

      # the beams must keep their depths and acrosstrack distances
      def beams(filename, fmt):
        cmd = [os.path.join(cmd_dir, 'mblist'), '-F%d' % fmt, '-I' + filename, '-MA', '-O#zD']
        output = subprocess.check_output(cmd, stderr=subprocess.STDOUT, cwd=tmpdir, env=env).decode()
        return [[float(v) for v in line.split()] for line in output.splitlines() if line.strip()]

      source = beams(src_name, iformat)
      converted = beams(ofile, 57)
      self.assertEqual(len(source), good_beams)
      self.assertEqual(len(converted), len(source))
      for src_beam, out_beam in zip(source, converted):
        self.assertEqual(src_beam[0], out_beam[0])
        self.assertAlmostEqual(src_beam[1], out_beam[1], delta=0.005)
        self.assertAlmostEqual(src_beam[2], out_beam[2], delta=0.005)

      # the pings must keep their heading
      def headings(filename, fmt):
        cmd = [os.path.join(cmd_dir, 'mblist'), '-F%d' % fmt, '-I' + filename, '-OMH']
        output = subprocess.check_output(cmd, stderr=subprocess.DEVNULL, cwd=tmpdir, env=env).decode()
        return [line.split()[1] for line in output.splitlines()]
      self.assertGreater(min(float(heading) for heading in headings(src_name, iformat)), 0.0)
      self.assertEqual(headings(src_name, iformat), headings(ofile, 57))

  def testOldSimradFormat51(self):
    self.CheckOldSimradToFormat57('mb51', 'tahoe_98_134.0.em1000.mb51', 51, 2, 120)

  def testOldSimradFormat54(self):
    self.CheckOldSimradToFormat57('mb54', 'TN136HS.309.snipped.mb54', 54, 2, 115)

  def testOldSimradFormat54KeepsFlags(self):
    self.CheckOldSimradToFormat57('mb54', 'TN136HS.309.snipped.mb54', 54, 2, 113,
                                  flag_beams=((17, 12), (18, 40)), flagged_beams=2)

  def testKongsbergHeadingWithoutPlatform(self):
    # Kongsberg EM122 .all data (format 58) preprocessed without a platform
    # file must keep the recorded heading in the format 59 output and in the
    # .fbt file. mbsys_simrad3_preprocess() used to add uninitialized platform
    # mount offsets, giving heading 0.000 in the .mb59 file and -21474836 in
    # the .fbt file instead of about 8.3 degrees. The test data are two pings
    # of a Sea Acceptance Test line of RV METEOR, 19 December 2011.
    # Uninitialized stack values change with the stack layout, and the old
    # code gave the correct heading by chance in some runs, so mbpreprocess
    # is run with a range of environment sizes, each of which must pass.
    cmd_dir = os.path.dirname(os.path.abspath(self.cmd))
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb58')
    src_name = '0008_20111219_210356_METEOR_EM122.snipped.all'
    env = dict(os.environ)
    env['PATH'] = cmd_dir + os.pathsep + env.get('PATH', '')

    def headings(tmpdir, filename, iformat):
      cmd = [os.path.join(cmd_dir, 'mblist'), '-I' + filename, '-F%d' % iformat, '-Q', '-OH']
      output = subprocess.check_output(cmd, stderr=subprocess.DEVNULL, cwd=tmpdir, env=env).decode()
      return [float(value) for value in output.split()]

    with tempfile.TemporaryDirectory() as tmpdir:
      shutil.copy(os.path.join(testdata, src_name), tmpdir)
      ofile = os.path.splitext(src_name)[0] + '.mb59'
      raw = headings(tmpdir, src_name, 58)
      self.assertEqual(2, len(raw))
      for value in raw:
        self.assertAlmostEqual(8.27, value, delta=0.05)

      cmd = [os.path.abspath(self.cmd), '--input=' + src_name, '--format=58']
      for pad in range(0, 256, 8):
        run_env = dict(env)
        run_env['MB_TEST_STACK_PAD'] = 'x' * pad
        subprocess.check_output(cmd, stderr=subprocess.STDOUT, cwd=tmpdir, env=run_env)
        for filename, iformat in ((ofile, 59), (ofile + '.fbt', 71)):
          preprocessed = headings(tmpdir, filename, iformat)
          self.assertEqual(len(raw), len(preprocessed), filename)
          for raw_value, value in zip(raw, preprocessed):
            self.assertAlmostEqual(raw_value, value, delta=0.1,
                                   msg='%s (environment padding %d)' % (filename, pad))

  def testKmallTravelTimeCorrection(self):
    # Kongsberg KMALL data (format 261): the sonar has already applied the
    # twoWayTravelTimeCorrection_sec of each sounding to its
    # twoWayTravelTime_sec, so mbsys_kmbes_preprocess() must use the travel
    # time as recorded. It used to add the correction a second time; the
    # depths that mbprocess then raytraced with the file's own sound speed
    # profile differed from Kongsberg's depths in the same file by 3.6 m rms
    # (up to 5.9 m) in this ping at 4.7 km depth, against 0.25 m rms (up to
    # 0.45 m) with the travel time as recorded. The test data are one ping of
    # an EM304 line of NOAA Ship Okeanos Explorer (cruise EX2401, 3 May 2024)
    # with the installation, runtime, sound speed profile, attitude, position,
    # surface sound speed and clock datagrams around it, copied unchanged from
    # the original file.
    cmd_dir = os.path.dirname(os.path.abspath(self.cmd))
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata', 'mb261')
    src_name = '0367_20240503_073513_EX2401_MB.snipped.kmall'
    ofile = os.path.splitext(src_name)[0] + '.mb261'
    pfile = os.path.splitext(src_name)[0] + 'p.mb261'
    env = dict(os.environ)
    env['PATH'] = cmd_dir + os.pathsep + env.get('PATH', '')

    def run(tmpdir, program, *args):
      cmd = [os.path.join(cmd_dir, program)] + list(args)
      subprocess.check_output(cmd, stderr=subprocess.STDOUT, cwd=tmpdir, env=env)

    def depths(tmpdir, filename):
      cmd = [os.path.join(cmd_dir, 'mblist'), '-F261', '-I' + filename, '-MA', '-ON#z']
      output = subprocess.check_output(cmd, stderr=subprocess.DEVNULL, cwd=tmpdir, env=env).decode()
      return {(int(ping), int(beam)): float(depth)
              for ping, beam, depth in (line.split() for line in output.splitlines() if line.strip())}

    with tempfile.TemporaryDirectory() as tmpdir:
      shutil.copy(os.path.join(testdata, src_name), tmpdir)
      run(tmpdir, 'mbpreprocess', '--input=' + src_name, '--format=261')
      run(tmpdir, 'mbsvplist', '-I', ofile, '-P')
      run(tmpdir, 'mbprocess', '-I', ofile)
      kongsberg = depths(tmpdir, src_name)
      processed = depths(tmpdir, pfile)
      self.assertEqual(757, len(kongsberg))
      self.assertEqual(sorted(kongsberg), sorted(processed))
      dz = [processed[key] - kongsberg[key] for key in kongsberg]
      # the depths were raytraced again, not copied
      self.assertGreater(sum(abs(d) > 0.001 for d in dz), 0.9 * len(dz))
      # 1 m is about 0.02 % of the depth
      rms = math.sqrt(sum(d * d for d in dz) / len(dz))
      self.assertLess(rms, 1.0)


class PreprocessTestCase(unittest.TestCase):
  """Functions of the tests below, which run the programs in a directory of their own."""

  def setUp(self):
    self.cmd_dir = os.path.abspath('../../src/utilities')
    self.env = dict(os.environ)
    self.env['PATH'] = self.cmd_dir + os.pathsep + self.env.get('PATH', '')
    tmpdir = tempfile.TemporaryDirectory()
    self.addCleanup(tmpdir.cleanup)
    self.dir = tmpdir.name
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    self.raw = {}
    for iformat, name in ((51, 'tahoe_98_134.0.em1000.mb51'), (54, 'TN136HS.309.snipped.mb54'),
                          (56, 'nbp1403-filtered-em120.mb56'), (58, '0008_20111219_210356_METEOR_EM122.snipped.all'),
                          (71, 'TN136HS.309.snipped.mb71'), (191, 'TN136HS.309.snipped.mb191')):
      with open(os.path.join(testdata, 'mb%d' % iformat, name), 'rb') as f:
        self.raw[iformat] = f.read()

  def write(self, name, content):
    with open(os.path.join(self.dir, name), 'wb') as f:
      f.write(content)

  def read(self, name):
    with open(os.path.join(self.dir, name), 'rb') as f:
      return f.read()

  def run_program(self, program, *args):
    result = subprocess.run([os.path.join(self.cmd_dir, program)] + list(args), cwd=self.dir, env=self.env,
                            check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    self.messages = result.stderr.decode()
    return result.stdout.decode()

  def soundings(self, name, iformat, fields='MN#XYHSRPrczDE'):
    # the good soundings of a file, one line each
    lines = self.run_program('mblist', '-F%d' % iformat, '-I' + name, '-MA', '-O' + fields).splitlines()
    self.assertGreater(len(lines), 100, name)
    return lines

  def preprocess(self, name, iformat, *options):
    # returns the name of the output file, in a directory of its own
    directory = 'o%d' % len(os.listdir(self.dir))
    os.mkdir(os.path.join(self.dir, directory))
    self.run_program('mbpreprocess', '--input=' + name, '--format=%d' % iformat, '--output-directory=' + directory,
                     *options)
    names = [n for n in os.listdir(os.path.join(self.dir, directory)) if re.search(r'\.mb\d+$', n)]
    self.assertEqual(1, len(names))
    return directory + '/' + names[0]

  def recalculated(self, name):
    # the soundings calculated again from travel times and angles
    self.run_program('mbsvplist', '-F59', '-I' + name, '-P')
    self.run_program('mbprocess', '-F59', '-I' + name)
    return self.soundings(name.replace('.mb59', 'p.mb59'), 59)


class MbpreprocessKongsbergTest(PreprocessTestCase):
  """Kongsberg .all data (formats 56 and 58) and the files that mbpreprocess makes from them (57 and 59).

  The test data are two EM122 pings of RV METEOR (format 58) and three EM120 pings (format 56).
  """

  def testSecondRun(self):
    # The pings of the output keep their values if it is preprocessed again.
    for iformat, name in ((56, 'a.mb56'), (58, 'a.mb58')):
      self.write(name, self.raw[iformat])
      first = self.preprocess(name, iformat)
      again = self.preprocess(first, iformat + 1)
      self.assertEqual(self.soundings(first, iformat + 1), self.soundings(again, iformat + 1))
      if iformat == 58:
        self.assertEqual(self.recalculated(first), self.recalculated(again))

  def testSecondRunKeepsFlags(self):
    # Soundings that were flagged stay flagged.
    for iformat, name in ((56, 'a.mb56'), (58, 'a.mb58')):
      self.write(name, self.raw[iformat])
      first = self.preprocess(name, iformat)
      self.run_program('mbclean', '-F%d' % (iformat + 1), '-I' + first, '-X20')
      self.run_program('mbprocess', '-F%d' % (iformat + 1), '-I' + first)
      root, suffix = os.path.splitext(first)
      edited = self.soundings(root + 'p' + suffix, iformat + 1)
      self.assertLess(len(edited), len(self.soundings(first, iformat + 1)))
      self.assertEqual(edited, self.soundings(self.preprocess(root + 'p' + suffix, iformat + 1), iformat + 1))

  def testSecondRunWithOptions(self):
    # An option that changes the motion has the same effect on the output file as on the original file.
    self.write('a.mb58', self.raw[58])
    first = self.preprocess('a.mb58', 58)
    unchanged = self.recalculated(first)
    # roll, pitch and heave at the times of the position records, changed by a constant angle
    motion = [[float(value) for value in line.split()]
              for line in self.run_program('mbnavlist', '-F58', '-Ia.mb58', '-NA', '-OMRPr').splitlines()]
    self.assertEqual(8, len(motion))
    self.write('motion.txt', ''.join('%.6f %.3f %.3f %.3f\n' % (time, roll + 1.0, pitch + 0.4, heave)
                                     for time, roll, pitch, heave in motion).encode())
    for options in (['--time-latency-constant=0.5', '--time-latency-apply-attitude'],
                    ['--attitude-file=motion.txt', '--attitude-file-format=1'],
                    ['--kluge-flipsign-roll'], ['--kluge-flipsign-pitch'], ['--attitude-zero-heave']):
      expected = self.recalculated(self.preprocess('a.mb58', 58, *options))
      self.assertNotEqual(unchanged, expected)
      self.assertEqual(expected, self.recalculated(self.preprocess(first, 59, *options)))

    # Positions that came from a navigation file stay if only the motion is replaced.
    self.write('nav.txt', ''.join('%.3f %.6f %.6f\n' % (motion[0][0] + i, -57.0, 36.0) for i in range(-60, 61)).encode())
    moved = self.preprocess('a.mb58', 58, '--nav-file=nav.txt', '--nav-file-format=1')
    for name in (moved, self.preprocess(moved, 59, '--attitude-file=motion.txt', '--attitude-file-format=1')):
      for line in self.soundings(name, 59, 'MXY'):
        self.assertAlmostEqual(-57.0, float(line.split()[1]), delta=0.15)
        self.assertAlmostEqual(36.0, float(line.split()[2]), delta=0.15)

  def depths(self, name, iformat):
    # time, sonar depth and depth of the good soundings
    return [[float(value) for value in line.split()] for line in self.soundings(name, iformat, 'Mcz')]

  def testSensordepthFile(self):
    # The sonar and its soundings move to the depths of a file, and stay there if the output is preprocessed again.
    for iformat, name in ((56, 'a.mb56'), (58, 'a.mb58')):
      self.write(name, self.raw[iformat])
      first = self.preprocess(name, iformat)
      before = self.depths(first, iformat + 1)
      self.write('depth.txt', ''.join('%.6f %.3f\n' % (time, depth + 5.0)
                                      for time, depth in sorted({(row[0], row[1]) for row in before})).encode())
      for source, source_format in ((name, iformat), (first, iformat + 1)):
        moved = self.preprocess(source, source_format, '--sensordepth-file=depth.txt', '--sensordepth-file-format=1')
        after = self.depths(moved, iformat + 1)
        self.assertEqual(len(before), len(after))
        for (time, sonar_depth, depth), row in zip(before, after):
          self.assertEqual(time, row[0])
          self.assertAlmostEqual(sonar_depth + 5.0, row[1], delta=0.011)
          self.assertAlmostEqual(depth + 5.0, row[2], delta=0.06)
        self.assertEqual(self.soundings(moved, iformat + 1),
                         self.soundings(self.preprocess(moved, iformat + 1), iformat + 1))

  def testSensordepthFileOfThePings(self):
    # With the depths that the sonar has the soundings are also calculated as before: how the depth changes until
    # the echo returns is taken from the heave, because the file has one value for each ping. If the sonar is 5 m
    # deeper the outer beams change by up to 0.29 m more or less than that, because their whole way through the water
    # is 5 m deeper.
    self.write('a.mb58', self.raw[58])
    first = self.preprocess('a.mb58', 58)
    pings = sorted({(row[0], row[1]) for row in self.depths(first, 59)})
    for shift, change in ((0.0, 0.0), (5.0, 5.0)):
      self.write('depth.txt', ''.join('%.6f %.4f\n' % (time, depth + shift) for time, depth in pings).encode())
      output = self.preprocess('a.mb58', 58, '--sensordepth-file=depth.txt', '--sensordepth-file-format=1')
      for old, new in zip(self.recalculated(first), self.recalculated(output)):
        # fields time, ping, beam, longitude, latitude, heading, speed, roll, pitch, heave, sonar depth, depth
        self.assertEqual(old.split()[:3], new.split()[:3])
        self.assertAlmostEqual(float(old.split()[11]) + change, float(new.split()[11]), delta=0.02 + 0.06 * shift)

  def testSensordepthFileAndNoHeave(self):
    # The same if the output is preprocessed again, also for a ping of a ship whose heave is 0.00 m by chance.
    self.write('a.mb58', self.raw[58])
    content = bytearray(self.read(self.preprocess('a.mb58', 58)))
    start = 0
    while start < len(content):
      if content[start + 5] == 0xE5:
        struct.pack_into('<h', content, start + 30, 0)
      start += 4 + struct.unpack_from('<I', content, start)[0]
    self.write('first.mb59', content)
    depths = sorted({(row[0], row[1]) for row in self.depths('first.mb59', 59)})
    self.assertEqual(2, len(depths))
    self.write('depth.txt', ''.join('%.6f %.3f\n' % depth for depth in depths).encode())
    expected = self.recalculated(self.preprocess('first.mb59', 59))
    self.assertEqual(expected, self.recalculated(self.preprocess('first.mb59', 59, '--sensordepth-file=depth.txt',
                                                                 '--sensordepth-file-format=1')))

  def testTransducerDepthOptions(self):
    # The transducer depth of formats 58 and 59 is the sensor depth, that of the heave, or both together.
    self.write('a.mb58', self.raw[58])
    first = self.preprocess('a.mb58', 58)
    before = self.depths(first, 59)
    self.write('depth.txt', b'1300000000.0 100.0\n1400000000.0 100.0\n')
    for source, iformat in (('a.mb58', 58), (first, 59)):
      for option, factor, depth in (('', 0.0, 100.0), ('--kluge-xducer-depth-from-sensordepth', 0.0, 100.0),
                                    ('--kluge-xducer-depth-from-heave', 1.0, 0.0),
                                    ('--kluge-xducer-depth-from-heave-and-sensordepth', 1.0, 100.0)):
        output = self.preprocess(source, iformat, '--sensordepth-file=depth.txt', '--sensordepth-file-format=1',
                                 *filter(None, [option]))
        for old, new in zip(before, self.depths(output, 59)):
          self.assertAlmostEqual(factor * old[1] + depth, new[1], delta=0.011, msg='%s %d' % (option, iformat))

  def sensors(self, active, *changes):
    # the EM122 file with the active position sensor (1 to 3) 5 m forward, and other changes of its installation text
    content = self.raw[58]
    for old, new in ((b'P%dX=0.00' % active, b'P%dX=5.00' % active), (b'APS=0', b'APS=%d' % (active - 1))) + changes:
      self.assertEqual(1, content.count(old), old)
      content = content.replace(old, new)
    return content

  def testPositionSensors(self):
    # The offsets of the position sensors are written also if the quality check of a position is off (P1Q=0) or
    # if the installation text has no such entry.
    for active in (1, 2, 3):
      self.write('a.mb58', self.sensors(active))
      first = self.preprocess('a.mb58', 58)
      expected = self.soundings(first, 59)
      for name, entry in (('off.mb58', b'P%dQ=0'), ('none.mb58', b'Q%dP=1')):
        self.write(name, self.sensors(active, *[(b'P%dQ=1' % n, entry % n) for n in (1, 2, 3)]))
        output = self.preprocess(name, 58)
        self.assertEqual(expected, self.soundings(output, 59))
        self.run_program('mbcopy', '-F59/59', '-I' + output, '-Ocopy.mb59')
        self.assertEqual(expected, self.soundings('copy.mb59', 59))

  def testMotionCompensatedPositions(self):
    # If the sonar has already taken the movement of the position sensor out of the positions (P1M=1), they are those
    # of a point at the water line: the height of the sensor makes no difference, and the result is that of positions
    # that are not compensated (P1M=0) of a sensor at the height of the water line (WLZ).
    for iformat, height, waterline, high in ((56, b'P1Z=-3.20', b'P1Z=-7.20', b'P1Z=-19.2'),
                                             (58, b'P1Z=0.00', b'P1Z=1.03', b'P1Z=-15.')):
      results = []
      for compensated, sensor in ((b'P1M=1', height), (b'P1M=1', high), (b'P1M=0', waterline), (b'P1M=0', high)):
        self.assertIn(b'P1M=0', self.raw[iformat])
        self.assertIn(height, self.raw[iformat])
        self.write('a.mb%d' % iformat, self.raw[iformat].replace(b'P1M=0', compensated).replace(height, sensor))
        output = self.preprocess('a.mb%d' % iformat, iformat)
        results.append(self.soundings(output, iformat + 1))
      self.assertEqual(results[0], results[1])
      self.assertEqual(results[0], results[2])
      self.assertNotEqual(results[0], results[3])

  def testPlacesOfTheArrays(self):
    # The sonar depth is that of the transmit array (S1Z), as in the values logged by the sonar.
    self.write('a.mb58', self.raw[58])
    first = self.preprocess('a.mb58', 58)
    self.assertIn(b'S2Y=-1.91,S2Z=7.01', self.raw[58])
    self.write('low.mb58', self.raw[58].replace(b'S2Z=7.01', b'S2Z=9.01'))
    self.assertEqual(self.depths(first, 59), self.depths(self.preprocess('low.mb58', 58), 59))

    # If the receive array is d = 20 m farther to starboard, the way of the sound from there and back is longer by
    # d * sin(angle) to a sounding on this side, and shorter on the other: with the same travel time the depth that
    # is calculated again changes by -d * sin(angle) * cos(angle) / 2.
    self.write('wide.mb58', self.raw[58].replace(b'S2Y=-1.91', b'S2Y=18.09'))
    self.checkDepthChange(first, self.preprocess('wide.mb58', 58), lambda ttime: 20.0)

  def testMovementOfTheShip(self):
    # The same holds if the ship moves to starboard while the sound is under way, here with 4 m/s.
    self.write('a.mb58', self.raw[58])
    pings = [line.split() for line in self.run_program('mblist', '-F58', '-Ia.mb58', '-OMXYH').splitlines()]
    time, longitude, latitude, heading = [float(value) for value in pings[0]]
    outputs = []
    for speed in (0.0, 4.0):
      lines = []
      for i in range(-300, 301):
        east = speed * i * math.cos(math.radians(heading)) / (111320.0 * math.cos(math.radians(latitude)))
        north = -speed * i * math.sin(math.radians(heading)) / 111320.0
        lines.append('%.3f %.9f %.9f\n' % (time + i, longitude + east, latitude + north))
      self.write('nav%d.txt' % speed, ''.join(lines).encode())
      outputs.append(self.preprocess('a.mb58', 58, '--nav-file=nav%d.txt' % speed, '--nav-file-format=1'))
    self.checkDepthChange(outputs[0], outputs[1], lambda ttime: 4.0 * ttime)

  def testUnknownSpeed(self):
    # After the last position the way of the ship comes from the speed of the ping, if it is known (not 65534 cm/s).
    self.write('a.mb58', self.raw[58])
    content = bytearray(self.read(self.preprocess('a.mb58', 58)))
    results = []
    for speed in (0, 65534):
      start = 0
      while start < len(content):
        if content[start + 5] == 0xE5:
          struct.pack_into('<H', content, start + 36, speed)
        start += 4 + struct.unpack_from('<I', content, start)[0]
      self.write('speed.mb59', content)
      results.append(self.recalculated(self.preprocess('speed.mb59', 59, '--time-latency-constant=0.5',
                                                       '--time-latency-apply-attitude')))
    self.assertEqual(results[0], results[1])

  def testLineAcross180Degrees(self):
    # The second ping lies between two position records. It stays there if the same value is added to all longitudes,
    # so that one of the two is west and the other one east of 180 degrees. In the second case the records have no
    # speed (65535), and it is calculated from the positions.
    for speed in (None, 65535):
      content = bytearray(self.raw[58])
      places = []
      start = 0
      while start < len(content):
        if content[start + 5] == ord('P'):
          places.append(start + 24)
          if speed:
            struct.pack_into('<H', content, start + 30, speed)
        start += 4 + struct.unpack_from('<I', content, start)[0]
      self.write('a.mb58', content)
      longitudes = [struct.unpack_from('<i', content, place)[0] for place in places]
      # every other record is from a second system, which the sonar does not use
      shift = 1800000000 - (longitudes[0] + longitudes[2]) // 2
      for place, longitude in zip(places, longitudes):
        longitude += shift
        struct.pack_into('<i', content, place, longitude - 3600000000 if longitude > 1800000000 else longitude)
      self.write('b.mb58', content)
      pings, moved = [[[float(value) for value in line.split()]
                       for line in self.run_program('mblist', '-F58', '-I' + name, '-OMXYS').splitlines()]
                      for name in ('a.mb58', 'b.mb58')]
      self.assertEqual(2, len(pings))
      for old, new in zip(pings, moved):
        difference = (new[1] - old[1] - shift * 1.0e-7 + 180.0) % 360.0 - 180.0
        self.assertAlmostEqual(0.0, difference, delta=3.0e-7)
        self.assertEqual(old[2:], new[2:])

  def testPingWithoutSoundSpeed(self):
    # If the last ping has no sound speed at the sonar, this stays so. mbprocess then takes that of the ping before.
    def places(content):
      # where the sound speed is in the travel time (N) and depth records (X, in format 59 0xE5) of the last ping
      found = []
      start = 0
      while start < len(content):
        size, = struct.unpack_from('<I', content, start)
        kind = content[start + 5]
        if kind in (ord('N'), ord('X'), 0xE5):
          ping, = struct.unpack_from('<H', content, start + 16)
          found.append((ping, start + {ord('N'): 20, ord('X'): 22, 0xE5: 38}[kind]))
        start += 4 + size
      return [place for ping, place in found if ping == max(found)[0]]

    content = bytearray(self.raw[58])
    for place in places(content):
      struct.pack_into('<H', content, place, 0)
    self.write('a.mb58', self.raw[58])
    self.write('none.mb58', content)
    first = self.preprocess('a.mb58', 58)
    second = self.preprocess('none.mb58', 58)
    output = self.read(second)
    self.assertEqual([0, 0], [struct.unpack_from('<H', output, place)[0] for place in places(output)])
    for old, new in zip(self.recalculated(first), self.recalculated(second)):
      for before, after in zip(old.split()[11:], new.split()[11:]):  # depth, across, along
        self.assertAlmostEqual(float(before), float(after), delta=0.1)

  def checkDepthChange(self, first, second, distance):
    # compares soundings calculated again; distance is that between the transmit and the receive array
    largest = 0.0
    for old, new in zip(self.recalculated(first), self.recalculated(second)):
      # fields time, ping, beam, longitude, latitude, heading, speed, roll, pitch, heave, sonar depth, depth, across, along
      old = [float(value) for value in old.split()]
      new = [float(value) for value in new.split()]
      self.assertEqual(old[:3], new[:3])
      angle = math.atan2(old[12], old[11])
      ttime = 2.0 * math.hypot(old[11], old[12]) / 1500.0
      change = -0.25 * distance(ttime) * math.sin(2.0 * angle)
      largest = max(largest, abs(change))
      self.assertAlmostEqual(change, new[11] - old[11], delta=0.3 + 0.1 * abs(change))
    self.assertGreater(largest, 4.0)

  def testOldDepthSensorEntry(self):
    # Older versions wrote an empty DSH entry without the comma after it.
    self.write('a.mb58', self.sensors(3))
    first = self.preprocess('a.mb58', 58)
    content = self.read(first)
    self.assertIn(b',DSH=NI,APS=2,', content)
    old = content.replace(b',DSO=0.000000,', b',DSO=0.000000000,').replace(b',DSH=NI,APS=2,', b',DSH=APS=2,')
    self.assertEqual(len(content), len(old))
    self.write('old.mb59', old)
    self.assertEqual(self.soundings(first, 59), self.soundings('old.mb59', 59))

  def testMotionSensorInUse(self):
    # The sonar can log two motion sensors and notes in each motion record whether it used it. Only the records
    # of the sensor in use give the roll, pitch and heave of the pings.
    def with_sensors(content, change):
      # the file with each motion record replaced by change(record, used)
      parts = []
      start = 0
      while start < len(content):
        size, = struct.unpack_from('<I', content, start)
        record = content[start:start + 4 + size]
        parts.append(change(record, record[-4] & 14 == 0) if record[5] == ord('A') else record)
        start += 4 + size
      return b''.join(parts)

    def motion(record, sensor, used, roll=0, unused=14):
      # a motion record as one of sensor 1 or 2, used by the sonar or not, with a change of the roll (0.01 degree)
      record = bytearray(record)
      for offset in range(26, len(record) - 4, 12):
        struct.pack_into('<h', record, offset, struct.unpack_from('<h', record, offset)[0] + roll)
      record[-4] = 16 * (sensor - 1) + (1 if used else unused)
      return bytes(record)

    # the EM120 file with a second sensor, which the sonar does not use
    self.write('a.mb56', self.raw[56])
    self.write('two.mb56', with_sensors(self.raw[56], lambda record, _: record + motion(record, 2, False, 200)))
    self.assertEqual(self.soundings('a.mb56', 56), self.soundings('two.mb56', 56))
    self.assertEqual(self.soundings(self.preprocess('a.mb56', 56), 57),
                     self.soundings(self.preprocess('two.mb56', 56), 57))

    # the same if the sonar uses the roll and pitch (2 and 4) of the first sensor and the heave (8) of the second
    self.write('split.mb56', with_sensors(self.raw[56], lambda record, _: motion(record, 1, False, 0, unused=8)
                                          + motion(record, 2, False, 200, unused=6)))
    self.assertEqual(self.soundings('a.mb56', 56), self.soundings('split.mb56', 56))
    self.assertEqual(self.soundings(self.preprocess('a.mb56', 56), 57),
                     self.soundings(self.preprocess('split.mb56', 56), 57))

    # the EM122 file logs two sensors and used the first: exchange their numbers
    self.write('a.mb58', self.raw[58])
    self.write('two.mb58', with_sensors(self.raw[58], lambda record, used: motion(record, 2 if used else 1, used)))
    first = self.preprocess('a.mb58', 58)
    second = self.preprocess('two.mb58', 58)
    self.assertEqual(self.soundings(first, 59), self.soundings(second, 59))
    self.assertEqual(self.recalculated(first), self.recalculated(second))
    options = ('--time-latency-constant=0.5', '--time-latency-apply-attitude')
    self.assertEqual(self.recalculated(self.preprocess(first, 59, *options)),
                     self.recalculated(self.preprocess(second, 59, *options)))

  def testPingsWithoutRecords(self):
    # A warning says how many pings are older than the first or younger than the last navigation or motion
    # record, or in a gap. With the file before in the datalist there are none.
    def earlier(seconds):
      # the EM122 file with earlier times
      content = bytearray(self.raw[58])
      start = 0
      while start < len(content):
        size, = struct.unpack_from('<I', content, start)
        time, = struct.unpack_from('<I', content, start + 12)
        struct.pack_into('<I', content, start + 12, time - 1000 * seconds)
        start += 4 + size
      return bytes(content)

    def height(seconds):
      # record with the height of the satellite antenna, a time after the first record of the file
      model, date, time, _, serial = struct.unpack_from('<H2I2H', self.raw[58], 6)
      record = struct.pack('<BH2I2HiBB', ord('h'), model, date, time + 1000 * seconds, 1, serial, 1500, 0, 3)
      return struct.pack('<IB', 24, 2) + record + struct.pack('<H', sum(record[:-1]) & 0xffff)

    def warnings(*names):
      self.write('list.mb-1', ''.join('%s 58\n' % name for name in names).encode())
      messages = subprocess.run([os.path.join(self.cmd_dir, 'mbpreprocess'), '--input=list.mb-1', '--format=-1'],
                                cwd=self.dir, env=self.env, check=True, stdout=subprocess.DEVNULL,
                                stderr=subprocess.PIPE).stderr.decode()
      return re.findall(r'Warning: (\d+) of (\d+) survey records of (\S+) are not covered by the navigation and\s+'
                        r'motion records of the input files \(up to ([0-9.]+) s from the nearest record\)', messages)

    self.write('line.mb58', self.raw[58])
    self.write('before.mb58', earlier(5))
    self.write('hour.mb58', earlier(3600))
    self.assertEqual([('1', '2', 'line.mb58', '0.07')], warnings('line.mb58'))
    self.assertEqual([('1', '2', 'before.mb58', '0.07')], warnings('before.mb58', 'line.mb58'))
    self.assertEqual([('1', '2', 'hour.mb58', '0.07'), ('1', '2', 'line.mb58', '0.07')],
                     warnings('hour.mb58', 'line.mb58'))
    # height records are not used for a ship: a gap between them does not matter
    self.write('gap.mb58', self.raw[58] + b''.join(height(seconds) for seconds in (-12, -11, -10, 10, 11, 12)))
    self.assertEqual([('1', '2', 'gap.mb58', '0.07')], warnings('gap.mb58'))


class MbpreprocessPlatformTest(PreprocessTestCase):
  """Platform files without one of the sources of data, or with fewer offsets than the sonar has arrays."""

  def platform(self, sonar, motion=('0/0/0/0/0/0',), missing=None):
    # The option to use a platform with a sonar and a motion sensor that have these offsets. The motion sensor is the
    # source of the position, depth, heading, roll and pitch, apart from the missing one.
    name = 'platform%d.plf' % len(os.listdir(self.dir))
    self.run_program('mbmakeplatform', '--output=' + name, '--add-sensor-sonar-multibeam',
                     *['--sensor-offsets=' + offsets for offsets in sonar],
                     *(['--sensor-source-bathymetry'] if missing != 'bathymetry' else []), '--end-sensor',
                     '--add-sensor-ins', *['--sensor-offsets=' + offsets for offsets in motion],
                     *['--sensor-source-' + source for source in ('position', 'depth', 'heading', 'rollpitch')
                       if source != missing], '--end-sensor')
    return '--platform-file=' + name

  def pings(self, name, iformat, output_format, *options):
    # time, position and depth of the sonar for each ping of the output, and the messages
    output = self.preprocess(name, iformat, *options)
    messages = self.messages
    listing = self.run_program('mblist', '-F%d' % output_format, '-I' + output, '-OMXYc')
    return [[float(value) for value in line.split()] for line in listing.splitlines()], messages

  def testMissingSource(self):
    # Without a depth sensor the sonar gets its position and keeps the depth of the data. Without a source of the
    # position, or of the heading, roll and pitch, the data do not change. No ping is lost.
    for iformat, output_format, number in ((51, 57, 2), (71, 71, 2), (191, 192, 2)):
      name = 'a.mb%d' % iformat
      self.write(name, self.raw[iformat])
      before, _ = self.pings(name, iformat, output_format)
      self.assertEqual(number, len(before))
      moved, messages = self.pings(name, iformat, output_format, self.platform(('2/3/-10/0/0/0',)))
      self.assertNotIn('SOURCE_', messages)
      after, messages = self.pings(name, iformat, output_format, self.platform(('2/3/-10/0/0/0',), missing='depth'))
      self.assertEqual(number, len(after))
      self.assertIn('SOURCE_DEPTH', messages)
      for old, both, new in zip(before, moved, after):
        self.assertEqual(both[:3], new[:3])
        east = (new[1] - old[1]) * 111320.0 * math.cos(math.radians(old[2]))
        north = (new[2] - old[2]) * 111320.0
        self.assertAlmostEqual(math.hypot(2.0, 3.0), math.hypot(east, north), delta=0.4)
        self.assertAlmostEqual(old[3], new[3], delta=0.011)
      for source in ('position', 'heading', 'rollpitch'):
        after, messages = self.pings(name, iformat, output_format, self.platform(('2/3/-10/0/0/0',), missing=source))
        self.assertEqual(number, len(after))
        for old, new in zip(before, after):
          for old_value, new_value, delta in zip(old, new, (0.0, 1.0e-6, 1.0e-6, 0.011)):
            self.assertAlmostEqual(old_value, new_value, delta=delta, msg='%d %s' % (iformat, source))
        self.assertIn('SOURCE_' + source.upper(), messages)

  def testMissingSourceOfAllData(self):
    # Of the offsets in a platform file format 58 uses only the angular offsets, in place of those in its installation
    # record, which stay in use if the source of the heading, of the roll and pitch, or of the bathymetry is missing.
    self.write('a.mb58', self.raw[58])
    before = self.soundings(self.preprocess('a.mb58', 58), 59)
    offsets = ('2/3/-10/0.5/1.0/0.3',) * 2
    turned = self.soundings(self.preprocess('a.mb58', 58, self.platform(offsets)), 59)
    self.assertNotEqual(before, turned)
    for source, expected in (('position', turned), ('depth', turned), ('heading', before), ('rollpitch', before),
                             ('bathymetry', before)):
      after = self.soundings(self.preprocess('a.mb58', 58, self.platform(offsets, missing=source)), 59)
      self.assertEqual(expected, after, source)

  def testOneSetOfOffsets(self):
    # The angular offsets of a sonar with one set of offsets are those of its transmit and its receive array.
    self.write('a.mb58', self.raw[58])
    one, two = [self.soundings(self.preprocess('a.mb58', 58, self.platform(('2/3/-10/0.5/1.0/0.3',) * number)), 59)
                for number in (1, 2)]
    self.assertEqual(two, one)

  def testSensorWithoutOffsets(self):
    # A sensor for which mbmakeplatform got no offsets is at the origin of the platform.
    for iformat, output_format in ((51, 57), (58, 59)):
      name = 'a.mb%d' % iformat
      self.write(name, self.raw[iformat])
      expected, after = [self.soundings(self.preprocess(name, iformat, self.platform(('2/3/-10/0.5/1.0/0.3',), motion)),
                                        output_format) for motion in (('0/0/0/0/0/0',), ())]
      self.assertEqual(expected, after)

  def testOldSimradFormats(self):
    # Formats 51 and 54 hold one transducer depth for all pings. Each ping gets the lever arm of the sonar once, and
    # its heading and the distances of its soundings do not change.
    for iformat in (51, 54):
      name = 'a.mb%d' % iformat
      self.write(name, self.raw[iformat])
      before, after = [[[float(value) for value in line.split()] for line in self.soundings(output, 57, 'NH#DEcz')]
                       for output in (self.preprocess(name, iformat),
                                      self.preprocess(name, iformat, self.platform(('0/0/-10/0/0/0',))))]
      self.assertEqual(len(before), len(after))
      for old, new in zip(before, after):
        self.assertEqual(old[:5], new[:5])
        self.assertAlmostEqual(old[5] + 10.0, new[5], delta=0.025)
        self.assertAlmostEqual(old[6] + 10.0, new[6], delta=0.025)


if __name__ == '__main__':
  unittest.main()
