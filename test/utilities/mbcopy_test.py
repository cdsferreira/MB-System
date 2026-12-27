#!/usr/bin/env python3

# Copyright 2019 Google Inc. All Rights Reserved.
#
# See README file for copying and redistribution conditions.

"""Tests for mbcopy command line app."""

import lzma
import math
import os
import shutil
import struct
import subprocess
import tempfile
import unittest


class MbcopyTest(unittest.TestCase):

  def setUp(self):
    self.cmd = '../../src/utilities/mbcopy'

  def testNoArgs(self):
    cmd = [self.cmd]
    raised = False
    try:
      subprocess.check_output(cmd, stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(3, e.returncode)
      self.assertIn(b'MBIO Error returned from function <mb_format>', e.output)
      self.assertIn(b'initialization failed', e.output)

    self.assertTrue(raised)

  def testHelp(self):
    cmd = [self.cmd, '-h']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('copies an input swath sonar data file to an output', output)
    self.assertIn('-Qsleep_factor', output)

  def testHelpVerbose2(self):
    cmd = [self.cmd, '-h', '-V', '-V']
    output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
    self.assertIn('Version', output)
    self.assertIn('copies an input swath sonar data file to an output', output)
    self.assertIn('-Qsleep_factor', output)
    self.assertIn('dbg2', output)
    self.assertIn('lonflip', output)
    self.assertIn('fbtversion:', output)

  def testTooManyStripModes(self):
    cmd = [self.cmd, '-n', '-n', '-n']
    try:
      output = subprocess.check_output(cmd, stderr=subprocess.STDOUT).decode()
      self.assertFalse(output)  # Should always fail if it gets here.
    except subprocess.CalledProcessError as e:
      self.assertEqual(9, e.returncode)
      output = e.output.decode()
      self.assertIn('Gave -n more than twice.', output)

  def testDslRecordHeaders(self):
    # The two bytes of a DSL 120 record header that have no meaning are written as 0.
    for file_format in 111, 112:
      with self.subTest(format=file_format), tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           'testdata/mb%d/TN136HS.309.snipped.mb%d' % (file_format, file_format))
        copy = os.path.join(tmp, 'copy.mb%d' % file_format)
        subprocess.check_output([self.cmd, '-F%d/%d' % (file_format, file_format), '-I' + src, '-O' + copy],
                                stderr=subprocess.STDOUT)
        with open(copy, 'rb') as f:
          data = f.read()
        records = 0
        start = 0
        while start < len(data):
          self.assertEqual(b'\0\0', data[start + 106:start + 108])
          records += 1
          start += struct.unpack_from('>I', data, start + 4)[0]
        self.assertGreater(records, 17)

  def copy(self, folder, source, target, *options, env=None):
    """Run mbcopy in a folder and return the exit code and the messages."""
    result = subprocess.run([os.path.abspath(self.cmd)] + list(options) + ['-I' + source, '-O' + target], cwd=folder,
                            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    return result.returncode, result.stdout.decode(errors='replace')

  def values(self, folder, file_format, name, *options):
    """The values that mblist gives for a file, as lists of numbers."""
    output = subprocess.check_output([os.path.abspath('../../src/utilities/mblist'), '-F%d' % file_format, '-I' + name] +
                                     list(options), cwd=folder, stderr=subprocess.DEVNULL, timeout=120)
    return [[float(value) for value in line.split()] for line in output.decode().splitlines()]

  def good_soundings(self, folder, file_format, name):
    """The good soundings of a file as lists of time, beam number, depth, acrosstrack and alongtrack distance."""
    return self.values(folder, file_format, name, '-MA', '-OM#zDE')

  def pings(self, folder, file_format, name, fields='zDE'):
    """The good soundings of each ping: beam number and list of depth, acrosstrack and alongtrack distance."""
    pings = []
    for beam, *values in self.values(folder, file_format, name, '-MA', '-O#' + fields):
      if not pings or beam <= max(pings[-1]):
        pings.append({})
      pings[-1][int(beam)] = values
    return pings

  def nadir(self, ping):
    """The beam number of the good sounding nearest to the sonar."""
    return min(ping, key=lambda beam: math.hypot(ping[beam][1], ping[beam][2]))

  def kmall(self, folder):
    """Two KMALL files: a ping with 800 beams, and two pings with two swaths each."""
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata/mb261')
    shutil.copyfile(os.path.join(testdata, '0367_20240503_073513_EX2401_MB.snipped.kmall'),
                    os.path.join(folder, 'one.kmall'))
    with lzma.open(os.path.join(testdata, 'EX2101_0351_cut.kmall.xz')) as source:
      with open(os.path.join(folder, 'two.kmall'), 'wb') as target:
        target.write(source.read())
    return 'one.kmall', 'two.kmall'

  def testCopyToOtherSonarSystem(self):
    # All good soundings must be the same in formats without a largest number of beams. The copy in format 71 starts with
    # comments. Format 72 has no beam flags, so that flagged soundings must not be in the copy.
    with tempfile.TemporaryDirectory() as folder:
      for name in self.kmall(folder):
        source = self.good_soundings(folder, 261, name)
        self.assertGreater(len(source), 700)
        self.assertEqual(0, self.copy(folder, name, 'copy.mb71', '-F261/71')[0])
        for source_format, source_name, target_format in ((261, name, 71), (261, name, 72), (261, name, 251),
                                                          (71, 'copy.mb71', 72), (71, 'copy.mb71', 251)):
          with self.subTest(name=name, source=source_format, target=target_format):
            code, messages = self.copy(folder, source_name, 'other', '-F%d/%d' % (source_format, target_format))
            self.assertEqual(0, code, messages)
            target = self.good_soundings(folder, target_format, 'other')
            self.assertEqual(len(source), len(target))
            for before, after in zip(source, target):
              for i, tolerance in (0, 0.001), (2, 0.5), (3, 0.5), (4, 0.5):
                self.assertAlmostEqual(before[i], after[i], delta=tolerance)

  def testCopyToFewerBeams(self):
    # The output formats hold at most 59, 151 and 255 beams: only the ones around the nadir are copied, and mbcopy says so.
    # The Hydrosweep formats (22 to 25) hold whole meters, no alongtrack distances, and 0 as distance of the middle beam.
    with tempfile.TemporaryDirectory() as folder:
      for name, beams_source in zip(self.kmall(folder), (800, 1600)):
        source = self.pings(folder, 261, name, 'zDEB')
        for target_format, beams, tolerance in ((22, 59, 1.0), (23, 59, 1.0), (24, 59, 1.0), (25, 59, 1.0), (43, 151, 0.01),
                                                (57, 255, 0.3)):
          with self.subTest(name=name, target=target_format):
            code, messages = self.copy(folder, name, 'other', '-F261/%d' % target_format)
            self.assertEqual(0, code, messages)
            self.assertIn('format %d holds at most %d beams of a ping, so of the %d beams only those around the nadir are copied'
                          % (target_format, beams, beams_source), messages)
            target = self.pings(folder, target_format, 'other', 'zD' if beams == 59 else 'zDEB')
            self.assertEqual(len(source), len(target))
            for before, after in zip(source, target):
              first = self.nadir(before) - beams // 2
              self.assertEqual({beam - first for beam in before if first <= beam < first + beams}, set(after))
              for beam, values in after.items():
                expected = before[beam + first]
                if beams == 59:
                  expected = [expected[0], 0.0 if beam == 29 else expected[1]]
                for value_before, value, delta in zip(expected, values, (tolerance, min(tolerance, 1.0), tolerance, 0.26)):
                  self.assertAlmostEqual(value_before, value, delta=delta)

  def testCopyToSingleBeam(self):
    # The files hold the time and position of the ping, and in the MGD77 formats the codes for values that are not known.
    with tempfile.TemporaryDirectory() as folder:
      for name in self.kmall(folder):
        # the depth is the one of the good sounding nearest to the sonar, also in a ping with two swaths
        source = [ping[self.nadir(ping)][0] for ping in self.pings(folder, 261, name)]
        for target_format, tolerance in (161, 0.11), (164, 0.11), (174, 0.001):
          with self.subTest(name=name, target=target_format):
            code, messages = self.copy(folder, name, 'other', '-F261/%d' % target_format)
            self.assertEqual(0, code, messages)
            target = [values[0] for values in self.values(folder, target_format, 'other', '-Oz')]
            self.assertEqual(len(source), len(target))
            for before, after in zip(source, target):
              self.assertAlmostEqual(before, after, delta=tolerance)

      name = self.kmall(folder)[0]
      time = self.good_soundings(folder, 261, name)[0][0]
      line = {}
      for target_format, tolerance in (161, 0.06), (172, 0.001), (174, 0.004):
        with self.subTest(target=target_format):
          code, messages = self.copy(folder, name, 'other', '-F261/%d' % target_format)
          self.assertEqual(0, code, messages)
          output = subprocess.check_output([os.path.abspath('../../src/utilities/mblist'), '-F%d' % target_format, '-Iother',
                                            '-OMXY'], cwd=folder, stderr=subprocess.DEVNULL, timeout=120).decode().split()
          self.assertAlmostEqual(time, float(output[0]), delta=tolerance)
          self.assertAlmostEqual(-159.920779, float(output[1]), delta=0.00002)
          self.assertAlmostEqual(19.646028, float(output[2]), delta=0.00002)
          with open(os.path.join(folder, 'other'), 'rb') as copy:
            line[target_format] = copy.read().decode(errors='replace')
      # types and qualities of the position and depth are not specified: 9, and 99 for the depth correction, in format 161,
      # and an empty field in format 174
      self.assertEqual('9000000046923999', line[161][-76:-60])
      fields = line[174].splitlines()[-1].split('\t')
      self.assertEqual(['', '', '', '4692.358887', '', '', '1'], fields[6:])

  def testEmptyFields(self):
    # In format 174 a field without a value is empty: a line without a depth does not have the one of the line before. In
    # format 161 the codes for types and qualities that are not specified are 9 and 99.
    with tempfile.TemporaryDirectory() as folder:
      with open(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                             'testdata/mb174/TN136HS.309.snipped.mb174'), newline='') as source:
        first, last = source.read().split('\r\n')[-3:-1]
      lines = [first, '\t'.join(first.split('\t')[:6]).replace('1.012222', '1.013000'), last]
      self.assertEqual([13, 6, 13], [len(line.split('\t')) for line in lines])
      with open(os.path.join(folder, 'line.mb174'), 'w', newline='') as source:
        source.write('\r\n'.join(lines + ['']))
      depths = self.values(folder, 174, 'line.mb174', '-MA', '-Oz')
      self.assertEqual([462.6, 462.4], [round(depth, 2) for depth, in depths])
      for target_format in 174, 161:
        with self.subTest(target=target_format):
          code, messages = self.copy(folder, 'line.mb174', 'copy', '-N', '-F174/%d' % target_format)
          self.assertEqual(0, code, messages)
          with open(os.path.join(folder, 'copy'), 'rb') as copy:
            data = copy.read()
          if target_format == 174:
            fields = [line.split('\t')[6:] for line in data.decode().split('\r\n')[:-1]]
            self.assertEqual([line.split('\t')[6:] for line in lines], fields)
          else:
            # type of the position, travel time, depth in steps of 0.1 m, its correction and its type
            codes = [data[i + 44:i + 60] for i in range(0, len(data), 120)]
            self.assertEqual([b'9000000004626999', b'9999999999999999', b'9000000004623999'], codes)

  def testCopyOfSouthernPosition(self):
    # Format 164 holds positions and depths, formats 167 and 175 navigation. The position of the pings is changed to a
    # southern latitude with minutes below 10. A copy without comments must have all pings, too.
    with tempfile.TemporaryDirectory() as folder:
      with open(os.path.join(folder, self.kmall(folder)[1]), 'rb') as source:
        data = bytearray(source.read())
      start = 0
      while start < len(data):
        if data[start + 4:start + 8] == b'#MRZ':
          # latitude and longitude follow 124 bytes after the common part, which starts with its size
          common, = struct.unpack_from('<H', data, start + 24)
          struct.pack_into('<2d', data, start + common + 148, -45.0123456789, 8.1234567891)
        start += struct.unpack_from('<I', data, start)[0]
      with open(os.path.join(folder, 'south.kmall'), 'wb') as source:
        source.write(data)
      times = [values[0] for values in self.values(folder, 261, 'south.kmall', '-OM')]
      self.assertEqual(2, len(times))
      for target_format, options in (164, []), (167, []), (167, ['-N']), (175, []), (175, ['-N']):
        with self.subTest(target=target_format, options=options):
          code, messages = self.copy(folder, 'south.kmall', 'other', '-F261/%d' % target_format, *options)
          self.assertEqual(0, code, messages)
          target = self.values(folder, target_format, 'other', '-OMXY')
          self.assertEqual(2, len(target))
          for time, (time_copy, longitude, latitude) in zip(times, target):
            if target_format != 164:
              self.assertAlmostEqual(time, time_copy, delta=0.002)
            self.assertAlmostEqual(8.1234567891, longitude, delta=0.000002)
            self.assertAlmostEqual(-45.0123456789, latitude, delta=0.000002)

  def testPingAveraging(self):
    with tempfile.TemporaryDirectory() as folder:
      name = self.kmall(folder)[1]
      times = sorted({values[0] for values in self.good_soundings(folder, 261, name)})
      self.assertEqual(2, len(times))
      # the second file starts with comments
      self.assertEqual(0, self.copy(folder, name, 'copy.mb71', '-F261/71')[0])
      # on Linux this fills new memory with a number, so that values that are not set cannot be zero by chance
      filled = dict(os.environ, MALLOC_PERTURB_='190')
      for source_format, source_name, env in (261, name, None), (71, 'copy.mb71', None), (71, 'copy.mb71', filled):
        with self.subTest(source=source_format, filled=env is not None):
          code, messages = self.copy(folder, source_name, 'average.mb71', '-F%d/71' % source_format, '-P2', env=env)
          self.assertEqual(0, code, messages)
          target = sorted({values[0] for values in self.good_soundings(folder, 71, 'average.mb71')})
          self.assertEqual(1, len(target))
          self.assertAlmostEqual(0.5 * sum(times), target[0], delta=0.002)
          # each depth is the mean of the good soundings of the beam
          depths = {}
          for ping in self.pings(folder, 261, name):
            for beam, values in ping.items():
              depths.setdefault(beam, []).append(values[0])
          average = self.pings(folder, 71, 'average.mb71')[0]
          self.assertEqual(set(depths), set(average))
          for beam, values in depths.items():
            self.assertAlmostEqual(sum(values) / len(values), average[beam][0], delta=0.1)

  def testPingAveragingOfOddNumber(self):
    # The last ping of a file with three pings is an average of its own.
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata/mb56/nbp1403-filtered-em120.mb56')
    with tempfile.TemporaryDirectory() as folder:
      pings = self.values(folder, 56, source, '-OMXYc')
      self.assertEqual(3, len(pings))
      code, messages = self.copy(folder, source, 'average.mb71', '-F56/71', '-P2')
      self.assertEqual(0, code, messages)
      averages = self.values(folder, 71, 'average.mb71', '-OMXYc')
      self.assertEqual(2, len(averages))
      expected = [[0.5 * (first + second) for first, second in zip(*pings[:2])], pings[2]]
      for average, values in zip(averages, expected):
        for a, b, delta in zip(average, values, (0.002, 0.000001, 0.000001, 0.002)):
          self.assertAlmostEqual(a, b, delta=delta)

  def testCopyOfCommentsOnly(self):
    # Without survey pings, here in the time window, mbcopy copies the comments also to the formats that it refuses otherwise.
    with tempfile.TemporaryDirectory() as folder:
      name = self.kmall(folder)[0]
      with open(os.path.join(folder, 'notes.txt'), 'w') as notes:
        notes.write('Survey note\n')
      copies = [(target, []) for target in (17, 21, 56, 58, 59, 88, 94, 132, 142, 151, 183, 191, 222, 241, 272)]
      copies.append((261, ['-P2']))
      for target_format, options in copies:
        with self.subTest(target=target_format):
          code, messages = self.copy(folder, name, 'other', '-F261/%d' % target_format, '-Cnotes.txt', '-B2030/1/1/0/0/0',
                                     '-E2031/1/1/0/0/0', *options)
          self.assertEqual(0, code, messages)
          comments = subprocess.check_output([os.path.abspath('../../src/utilities/mbinfo'), '-C', '-F%d' % target_format,
                                              '-Iother'], cwd=folder, stderr=subprocess.DEVNULL, timeout=120)
          self.assertIn(b'  Survey note\n', comments)
          self.assertIn(b'  Output MBIO format: %d\n' % target_format, comments)

  def testCommentsBeforePings(self):
    # mbcopy writes its comments before the first ping. The drivers of these formats took the numbers of beams and pixels from a
    # record that was not set for them. On Linux new memory is filled with a number, so that they cannot be zero by chance.
    filled = dict(os.environ, MALLOC_PERTURB_='192')
    with tempfile.TemporaryDirectory() as folder:
      name = self.kmall(folder)[1]
      for target_format in 61, 62, 63, 64, 81, 82, 101:
        with self.subTest(target=target_format):
          code, messages = self.copy(folder, name, 'other', '-F261/%d' % target_format, '-B2030/1/1/0/0/0', '-E2031/1/1/0/0/0',
                                     env=filled)
          self.assertEqual(0, code, messages)

  def testUnsupportedCopy(self):
    # Files of these formats need more than the values of the pings: no output file may be made that cannot be read.
    with tempfile.TemporaryDirectory() as folder:
      name = self.kmall(folder)[0]
      self.assertEqual(0, self.copy(folder, name, 'copy.mb71', '-F261/71')[0])
      copies = [(261, name, target, []) for target in (17, 21, 41, 56, 58, 59, 75, 88, 89, 132, 142, 160, 173, 182, 201, 233,
                                                       241, 271)]
      copies += [(71, 'copy.mb71', 261, []), (261, name, 261, ['-P2'])]
      for source_format, source_name, target_format, options in copies:
        with self.subTest(source=source_format, target=target_format, options=options):
          code, messages = self.copy(folder, source_name, 'other', '-F%d/%d' % (source_format, target_format), *options)
          self.assertEqual(9, code, messages)
          self.assertIn('Requested copy from format %d to format %d' % (source_format, target_format), messages)
          self.assertIn('Output format 71', messages)
          self.assertFalse(os.path.exists(os.path.join(folder, 'other')))

  def testStandardOutput(self):
    # Without -O the output goes to the standard output, or is refused if a library writes the files.
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    for file_format, name in ((58, 'mb58/0008_20111219_210356_METEOR_EM122.snipped.all'),
                              (71, 'mb71/TN136HS.309.snipped.mb71'),
                              (261, 'mb261/0367_20240503_073513_EX2401_MB.snipped.kmall'),
                              (160, 'mb160/TN136HS.309.snipped.mb160')):
      with self.subTest(format=file_format), tempfile.TemporaryDirectory() as folder:
        source = os.path.join(testdata, name)
        code, messages = self.copy(folder, source, 'copy', '-N', '-F%d/%d' % (file_format, file_format))
        self.assertEqual(0, code, messages)
        result = subprocess.run([os.path.abspath(self.cmd), '-N', '-F%d/%d' % (file_format, file_format), '-I' + source],
                                cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
        self.assertEqual(['copy'], os.listdir(folder))
        if file_format == 160:
          self.assertEqual(2, result.returncode)
          self.assertIn(b'Multibeam File <stdout> not initialized for writing', result.stderr)
        else:
          self.assertEqual(0, result.returncode)
          with open(os.path.join(folder, 'copy'), 'rb') as copy:
            self.assertTrue(result.stdout == copy.read())

  def testCommentsAreCopiedWhole(self):
    # The drivers of these formats used to cut each comment off after 7 characters,
    # on reading and in format 231 on writing too. The input is a real EM120 file.
    # Formats 32, 33 and 231 (lidar) cannot take its pings, and mbcopy refuses to copy
    # them, so a time window leaves them out.
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata/mb56/nbp1403-filtered-em120.mb56')
    mbcopy = os.path.abspath(self.cmd)
    mbinfo = os.path.join(os.path.dirname(mbcopy), 'mbinfo')
    note = ' '.join(['comment'] * 16)  # 127 characters, the most that format 71 can store
    no_pings = ['-B2030/1/1/0/0/0', '-E2031/1/1/0/0/0']
    for mb_format, options in ((32, no_pings), (33, no_pings), (71, []), (167, []), (231, no_pings)):
      with self.subTest(format=mb_format), tempfile.TemporaryDirectory() as tmp:
        shutil.copy(source, os.path.join(tmp, 'line.mb56'))
        with open(os.path.join(tmp, 'notes.txt'), 'w') as notes:
          notes.write(note + '\n')
        copy = 'copy.mb%d' % mb_format
        subprocess.check_output([mbcopy, '-F56/%d' % mb_format, '-Iline.mb56', '-O' + copy, '-Cnotes.txt'] + options,
                                stderr=subprocess.STDOUT, cwd=tmp, timeout=60)
        output = subprocess.check_output([mbinfo, '-C', '-F%d' % mb_format, '-I' + copy],
                                         stderr=subprocess.STDOUT, cwd=tmp, timeout=60).decode('latin-1')
        comments = output.split('Comments in file')[1].split('Data Totals:')[0].splitlines()
        for comment in (note,
                        'Control Parameters:',
                        '  Input file:         line.mb56',
                        '  Input MBIO format:  56',
                        '  Output file:        ' + copy,
                        '  Output MBIO format: %d' % mb_format,
                        '  Longitude bounds:   -360.000000 360.000000'):
          self.assertIn('  ' + comment, comments)

  def runProgram(self, directory, program, *options):
    """Runs a program of the same build in a directory; returns the lines it prints and its messages."""
    program = os.path.join(os.path.dirname(os.path.abspath(self.cmd)), program)
    result = subprocess.run([program] + list(options), stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=directory,
                            timeout=60, check=True)
    return result.stdout.decode('latin-1').splitlines(), result.stderr.decode('latin-1')

  def soundings(self, directory, file, mb_format, values='zDEF'):
    """Ping, beam and values (depth, acrosstrack and alongtrack distance, flag) of all beams, one line for each."""
    return self.runProgram(directory, 'mblist', '-F%d' % mb_format, '-I' + file, '-MA', '-U3', '-ON#' + values)[0]

  def testMergeFileReplacesAllSoundings(self):
    # --merge-file puts the bathymetry of a processed file into the raw file: every sounding
    # of the output must be the one of the processed file, the rest that of the raw file.
    # All files are real. When a file is opened, these formats give another number of beams
    # than the pings have: 151 (formats 42 and 43), none (71) and 254 (121).
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    for name, mb_format, soundings in (('TN136HS.309.snipped.mb42', 42, 2 * 59),
                                       ('TN136HS.309.snipped.mb43', 43, 2 * 59),
                                       ('TN136HS.309.snipped.mb71', 71, 2 * 59),
                                       ('0156_20170314_153843_EX1703_MB-EM302.snipped.mb121', 121, 2 * 432),
                                       ('0107_20211101_081015_EX2107_MB_EM304.snipped.mb121', 121, 800)):
      with self.subTest(file=name), tempfile.TemporaryDirectory() as tmp:
        shutil.copy(os.path.join(testdata, 'mb%d' % mb_format, name), os.path.join(tmp, 'raw'))

        # processing: the five outer beams of each side flagged, a roll bias of one degree
        self.runProgram(tmp, 'mbclean', '-F%d' % mb_format, '-Iraw', '-X5')
        self.runProgram(tmp, 'mbset', '-F%d' % mb_format, '-Iraw', '-PROLLBIAS:1.0', '-PROLLBIASMODE:1')
        self.runProgram(tmp, 'mbprocess', '-F%d' % mb_format, '-Iraw', '-Oprocessed')
        self.runProgram(tmp, 'mbcopy', '-F%d/%d/%d' % (mb_format, mb_format, mb_format), '-Iraw', '-Mprocessed',
                        '-Omerged')

        raw, processed, merged = [self.soundings(tmp, file, mb_format) for file in ('raw', 'processed', 'merged')]
        self.assertEqual(soundings, len(raw))
        self.assertNotEqual(raw, processed)
        if mb_format == 71:
          # this format rounds the values again, with a scale factor for each ping
          self.assertEqual(len(processed), len(merged))
          for line, expected in zip(merged, processed):
            for value, expected_value in zip(line.split(), expected.split()):
              if value != expected_value:
                self.assertAlmostEqual(float(expected_value), float(value), delta=0.02)
        else:
          self.assertEqual(processed, merged)

        # the amplitudes stay
        self.assertEqual(self.soundings(tmp, 'raw', mb_format, 'B'), self.soundings(tmp, 'merged', mb_format, 'B'))

  def testMergeFileWithOtherBeams(self):
    # A ping with another number of beams in the merge file cannot be merged. It is left out,
    # and the program says so, in copies within a format, to format 71 and to other formats.
    # The merge file here is a copy of the same line in a Sea Beam format, which has room for
    # 19 of the 59 beams.
    testdata = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata')
    with tempfile.TemporaryDirectory() as tmp:
      for mb_format in (42, 71):
        shutil.copy(os.path.join(testdata, 'mb%d' % mb_format, 'TN136HS.309.snipped.mb%d' % mb_format),
                    os.path.join(tmp, 'raw%d' % mb_format))
      self.runProgram(tmp, 'mbcopy', '-F71/11', '-Iraw71', '-Oother', '-N')
      self.assertEqual(2 * 19, len(self.soundings(tmp, 'other', 11)))
      for iformat, oformat in ((71, 71), (42, 71), (42, 24)):
        with self.subTest(input_format=iformat, output_format=oformat):
          messages = self.runProgram(tmp, 'mbcopy', '-F%d/%d/11' % (iformat, oformat), '-Iraw%d' % iformat, '-Mother',
                                     '-Omerged%d' % oformat, '-N')[1]
          self.assertIn('Warning: 2 pings were left out, because they have another number of beams in the merge file:',
                        messages)
          self.assertEqual([], self.soundings(tmp, 'merged%d' % oformat, oformat))

  def testMergeFileWithTwoHeads(self):
    # The pings of the two heads of a sonar can have the same time, and each has a partner of
    # its own in the merge file. Here the second ping of a real file gets the time of the first
    # one plus 1 ms, as in the files of an EM 2040 with two heads.
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata/mb71/TN136HS.309.snipped.mb71')
    with open(source, 'rb') as f:
      line = f.read()
    second = struct.pack('>d', 1004918509.0)
    self.assertEqual(1, line.count(second))
    with tempfile.TemporaryDirectory() as tmp:
      with open(os.path.join(tmp, 'raw'), 'wb') as f:
        f.write(line.replace(second, struct.pack('>d', 1004918504.001)))
      raw = self.soundings(tmp, 'raw', 71, 'M')
      self.assertEqual({'1004918504.000000', '1004918504.001000'}, {row.split()[2] for row in raw})

      self.runProgram(tmp, 'mbclean', '-F71', '-Iraw', '-X5')
      self.runProgram(tmp, 'mbprocess', '-F71', '-Iraw', '-Oprocessed')
      self.runProgram(tmp, 'mbcopy', '-F71/71/71', '-Iraw', '-Mprocessed', '-Omerged')
      processed, merged = [[[float(value) for value in row.split()] for row in self.soundings(tmp, file, 71)]
                           for file in ('processed', 'merged')]
      self.assertEqual(2 * 59, len(merged))
      for row, expected in zip(merged, processed):
        for value, expected_value in zip(row, expected):
          if not math.isnan(expected_value):
            self.assertAlmostEqual(expected_value, value, delta=0.02)

  def testCommentsInCopiesToOtherFormats(self):
    # The comments of the input file are passed on, wherever they stand. The real file begins
    # with comments of an earlier mbcopy; two copies of it in a row also have them between the pings.
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'testdata/mb71/TN136HS.309.snipped.mb71')
    with open(source, 'rb') as f:
      line = f.read()
    with tempfile.TemporaryDirectory() as tmp:
      shutil.copy(source, os.path.join(tmp, 'line'))
      self.runProgram(tmp, 'mbcopy', '-F71', '-Iline', '-Opings', '-N')
      with open(os.path.join(tmp, 'pings'), 'rb') as f:
        pings = f.read()
      for name, data, comments in (('before', line, 1), ('between', pings + line, 1), ('both', line + line, 2)):
        with open(os.path.join(tmp, name), 'wb') as f:
          f.write(data)
        times = self.runProgram(tmp, 'mblist', '-F71', '-I' + name, '-U3', '-OM')[0]
        for oformat in (11, 24, 171):
          with self.subTest(comments=name, output_format=oformat):
            self.runProgram(tmp, 'mbcopy', '-F71/%d' % oformat, '-I' + name, '-Ocopy')
            self.assertEqual(times, self.runProgram(tmp, 'mblist', '-F%d' % oformat, '-Icopy', '-U3', '-OM')[0])
            info = self.runProgram(tmp, 'mbinfo', '-F%d' % oformat, '-Icopy', '-C')[0]
            # the comments of the input and those of the copy itself
            self.assertEqual(comments + 1, sum('Control Parameters:' in row for row in info))

  # TODO(schwehr): Add tests of actual usage.


if __name__ == '__main__':
  unittest.main()
