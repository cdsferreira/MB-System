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
      output = subprocess.check_output(cmd, stderr=subprocess.STDOUT, cwd=tmpdir, env=env).decode()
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


if __name__ == '__main__':
  unittest.main()
