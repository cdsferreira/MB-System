#!/usr/bin/env python3

# See README file for copying and redistribution conditions.

"""Tests of whole KMALL files (format 261): the datagrams must be the same behind mbcopy and mbpreprocess, and damage to
one datagram must not cost any other one.

The survey data are two pings of an EM 304 with two swaths each (NOAA Ship Okeanos Explorer, cruise EX2101, whole
datagrams copied from the raw file). No water column data (#MWC) that can be redistributed exist, so they are made
here: each datagram belongs to a real swath and holds numbers that make misplaced samples visible.
"""

import datetime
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


def with_bytes(datagram, position, new):
  """A datagram with other bytes at a position, which counts from the end if it is negative."""
  start = position % len(datagram)
  return datagram[:start] + new + datagram[start + len(new):]


def sounding(datagram, i):
  """The position of a sounding in a #MRZ datagram."""
  ping = 24 + struct.unpack_from('<H', datagram, 24)[0]
  sectors = ping + struct.unpack_from('<H', datagram, ping)[0]
  number, size = struct.unpack_from('<HH', datagram, ping + 92)
  receiver = sectors + number * size
  bytes_receiver, _, _, bytes_sounding = struct.unpack_from('<4H', datagram, receiver)
  _, classes, bytes_class = struct.unpack_from('<3H', datagram, receiver + 26)
  return receiver + bytes_receiver + classes * bytes_class + i * bytes_sounding


def with_samples(swath, total):
  """A swath (#MRZ) of 800 soundings with more sidescan samples, which belong to its last sounding."""
  last = sounding(swath, 799) + 118
  more = total - (len(swath) - 4 - sounding(swath, 800)) // 2
  size = len(swath) + 2 * more
  samples, = struct.unpack_from('<H', swath, last)
  swath = with_bytes(swath, last, struct.pack('<H', samples + more))
  return struct.pack('<I', size) + swath[4:-4] + bytes(2 * more) + struct.pack('<I', size)


def seconds(datagram):
  """The time of a datagram."""
  time, nanoseconds = struct.unpack_from('<2I', datagram, 12)
  return time + 1.0e-9 * nanoseconds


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

  def messages(self, data):
    """What a program that reads a file writes to the standard error output."""
    with tempfile.TemporaryDirectory() as directory:
      with open(os.path.join(directory, 'line.kmall'), 'wb') as f:
        f.write(data)
      return self.run_program(directory, 'mbinfo', '-F261', '-Iline.kmall')[1]

  def assert_datagrams(self, written, expected):
    """A written file has to hold the expected datagrams: position (#SPO) and clock (#SCL) byte for byte, motion (#SKM)
    and survey data (#MRZ) by their headers, as mbpreprocess changes values in them."""
    for name in '#SPO', '#SCL':
      self.assertEqual(sorted(select(written, name)), sorted(datagram for datagram in expected if kind(datagram) == name))
    for name, size in ('#SKM', 20), ('#MRZ', 36):
      self.assertEqual(sorted(datagram[:size] for datagram in select(written, name)),
                       sorted(datagram[:size] for datagram in expected if kind(datagram) == name))

  def testWaterColumnFile(self):
    for phase in 0, 1, 2:
      water = [water_column(swath, phase=phase) for swath in select(self.kmall, '#MRZ')]
      data = b''.join(select(self.kmall, '#IIP', '#IOP', '#SVP') + water)
      for output, written in self.outputs(data, 'line.kmwcd'):
        with self.subTest(output=output, phase=phase):
          self.assertEqual(select(written, '#MWC'), water)

  def testWaterColumnOfPings(self):
    """The water column can be in the survey file, and pings without it are possible. It stays through all programs, unless
    it is left out with an option of mbpreprocess."""
    swaths = select(self.kmall, '#MRZ')
    for having in (0, 1, 2, 3), (2, 3), (1,), (0, 3):
      water = [water_column(swaths[i]) for i in having]
      data = self.kmall + b''.join(water)
      for output, written in self.outputs(data):
        with self.subTest(having=having, output=output):
          self.assertEqual(select(written, '#MWC'), water)
          self.assert_datagrams(written, list(datagrams(self.kmall)))
      without = dict(self.outputs(data, options=['--ignore-water-column']))['line.mb261']
      with self.subTest(having=having, output='without water column'):
        self.assertEqual(select(without, '#MWC'), [])
        self.assert_datagrams(without, list(datagrams(self.kmall)))
    with tempfile.TemporaryDirectory() as directory:
      with open(os.path.join(directory, 'line.mb261'), 'wb') as f:
        f.write(written)
      self.run_program(directory, 'mbset', '-F261', '-Iline.mb261', '-PDRAFTMODE:1', '-PDRAFTOFFSET:0.0')
      self.run_program(directory, 'mbprocess', '-F261', '-Iline.mb261')
      with open(os.path.join(directory, 'linep.mb261'), 'rb') as f:
        self.assertEqual(select(f.read(), '#MWC'), water)
    # with a new time of the pings the water column gets it as well, and stays with its ping
    data = self.kmall + b''.join(water_column(swath) for swath in swaths)
    later = dict(self.outputs(data, options=['--time-latency-constant=-60.0', '--time-latency-apply-survey']))['line.mb261']
    for output, written in ('line.mb261', later), ('copy.mb261', dict(self.outputs(later))['copy.mb261']):
      with self.subTest(output=output, time='changed'):
        self.assertEqual([kind(datagram) for datagram in select(written, '#MRZ', '#MWC')], 2 * ['#MRZ', '#MRZ', '#MWC', '#MWC'])
        for name in '#MRZ', '#MWC':
          for swath, datagram in zip(swaths, select(written, name)):
            self.assertAlmostEqual(seconds(datagram) - seconds(swath), 60.0, delta=0.00001)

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

  def testClosingSizes(self):
    """Each datagram ends with its size. It is 0 in the motion datagrams that are made of the navigation of the HISAS
    sonar of HUGIN AUVs."""
    original = list(datagrams(self.kmall))
    data = b''.join(with_bytes(datagram, -4, bytes(4)) if kind(datagram) in ('#SKM', '#SCL') else datagram
                    for datagram in original)
    for output, written in self.outputs(data):
      with self.subTest(output=output):
        self.assert_datagrams(written, original)
        for datagram in datagrams(written):
          self.assertEqual(datagram[:4], datagram[-4:])
    self.assertNotIn('skipped', self.messages(data))

  def testWrongSize(self):
    """A datagram with a wrong size at its start cannot be read, but all other ones can."""
    original = list(datagrams(self.kmall))
    for name in '#SPO', '#SKM', '#MRZ':
      wrong = [kind(datagram) for datagram in original].index(name)
      size = len(original[wrong])
      for new in 0, size + 5, len(self.kmall), 0xffffffff:
        changed = list(original)
        changed[wrong] = with_bytes(original[wrong], 0, struct.pack('<I', new))
        data = b''.join(changed)
        for output, written in self.outputs(data):
          with self.subTest(name=name, new=new, output=output):
            self.assert_datagrams(written, [d for d in original[:wrong] + original[wrong + 1:]
                                            if name != '#MRZ' or kind(d) != name] +
                                  (select(written, '#MRZ') if name == '#MRZ' else []))
        with self.subTest(name=name, new=new):
          self.assertIn('skipped %d bytes before record' % size, self.messages(data))

  def testCutFile(self):
    """A file that ends in the middle of a datagram holds all datagrams before it."""
    original = list(datagrams(self.kmall))
    for left in 3, 19, 30, len(original[-1]) - 1:
      data = b''.join(original[:-1]) + original[-1][:left]
      for output, written in self.outputs(data):
        with self.subTest(left=left, output=output):
          self.assert_datagrams(written, original[:-1])
      with self.subTest(left=left):
        self.assertIn('skipped %d bytes at the end of the file' % left, self.messages(data))

  def soundings(self, data):
    """The number of soundings that mblist reads for each ping of a file."""
    with tempfile.TemporaryDirectory() as directory:
      with open(os.path.join(directory, 'line.mb261'), 'wb') as f:
        f.write(data)
      lines = self.run_program(directory, 'mblist', '-F261', '-Iline.mb261', '-MA', '-ON#')[0].split('\n')
    pings = [int(line.split()[0]) for line in lines if line]
    return [pings.count(ping) for ping in sorted(set(pings))]

  def testDamagedDatagrams(self):
    """Datagrams with an impossible number of samples, sectors, soundings or swaths are left out with a message, and all
    other ones are read: also the other swath of the same ping."""
    original = list(datagrams(self.kmall))
    for name, position, new in (('#SKM', 26, b'\xff\xff'),       # samples
                                ('#SVP', 22, b'\xff\xff'),       # points of the profile
                                ('#MRZ', 28, b'\x02\xc8'),       # place of the swath
                                ('#MRZ', 30, b'\xc8\x05'),       # swaths of the ping
                                ('#MRZ', 36 + 92, b'\xc8\x00'),  # sectors
                                ('#MRZ', 36 + 92, b'\xff\xff')):
      wrong = [kind(datagram) for datagram in original].index(name)
      changed = list(original)
      changed[wrong] = with_bytes(original[wrong], position, new)
      expected = original[:wrong] + original[wrong + 1:]
      data = b''.join(changed)
      for output, written in self.outputs(data):
        with self.subTest(name=name, position=position, new=new, output=output):
          self.assert_datagrams(written, expected)
          self.assertEqual(len(select(written, '#SVP')), len(select(b''.join(expected), '#SVP')))
          self.assertEqual(self.soundings(written), self.soundings(b''.join(expected)))
      with self.subTest(name=name, position=position, new=new):
        self.assertIn('Dropping unreadable %s datagram' % name[1:], self.messages(data))
    # the largest number of sidescan samples of a swath is 60000
    wrong = [kind(datagram) for datagram in original].index('#MRZ')
    for samples in 60000, 60001:
      swath = with_samples(original[wrong], samples)
      expected = original[:wrong] + ([swath] if samples == 60000 else []) + original[wrong + 1:]
      data = b''.join(original[:wrong] + [swath] + original[wrong + 1:])
      for output, written in self.outputs(data):
        with self.subTest(samples=samples, output=output):
          self.assert_datagrams(written, expected)
          self.assertEqual(self.soundings(written), self.soundings(b''.join(expected)))
      with self.subTest(samples=samples):
        self.assertEqual('Dropping unreadable MRZ datagram' in self.messages(data), samples > 60000)

  def testMissingSwath(self):
    """A ping without one of its swaths, e.g. at the end of a file, is read with the other one."""
    original = list(datagrams(self.kmall))
    swaths = [i for i, datagram in enumerate(original) if kind(datagram) == '#MRZ']
    both = self.soundings(self.kmall)
    for missing in ([0], [1], [3], [0, 2], [1, 3], [0, 3]):
      expected = [datagram for i, datagram in enumerate(original) if i not in [swaths[j] for j in missing]]
      data = b''.join(expected)
      for output, written in self.outputs(data):
        with self.subTest(missing=missing, output=output):
          self.assert_datagrams(written, expected)
          for ping, n in enumerate(self.soundings(written)):
            if ping in [j // 2 for j in missing]:
              self.assertTrue(0.4 * both[ping] < n < 0.6 * both[ping])
            else:
              self.assertEqual(n, both[ping])

  def testMissingExtension(self):
    """MB-System adds the navigation of each swath (#XMT) and the sidescan of each ping (#XMS): a swath without navigation
    is left out, a ping without sidescan is kept."""
    preprocessed = dict(self.outputs(self.kmall))['line.mb261']
    original = list(datagrams(preprocessed))
    both = self.soundings(preprocessed)
    for name, swaths, pings in ('#XMT', 3, [0.5, 1]), ('#XMS', 4, [1, 1]):
      wrong = [kind(datagram) for datagram in original].index(name)
      written = dict(self.outputs(b''.join(original[:wrong] + original[wrong + 1:])))['copy.mb261']
      with self.subTest(name=name):
        self.assertEqual([len(select(written, kind)) for kind in ('#MRZ', '#XMT', '#XMS')], [swaths, swaths, 2])
        for n, before, part in zip(self.soundings(written), both, pings):
          self.assertAlmostEqual(n / before, part, delta=0.1)
        self.assertEqual(select(written, '#XMS')[1], select(preprocessed, '#XMS')[1])

  def testOldExtension(self):
    """In files that were processed in 2019 the datagrams of MB-System have version 0 (#XMB, #XMS) and the navigation of the
    swaths (#XMT) is missing: they give the positions and soundings of the raw file, too."""
    def values(data, *options):
      with tempfile.TemporaryDirectory() as directory:
        with open(os.path.join(directory, 'line.mb261'), 'wb') as f:
          f.write(data)
        lines = self.run_program(directory, 'mblist', '-F261', '-Iline.mb261', *options)[0].split('\n')
      return [[float(value) for value in line.split()] for line in lines if line]
    def submerged(data):  # the depth of the sonar and of the water level as in the data of an underwater vehicle
      return b''.join(with_bytes(datagram, 36 + 104, struct.pack('<2f', 100.0, -101.5)) if kind(datagram) == '#MRZ' else datagram
                      for datagram in datagrams(data))
    preprocessed = dict(self.outputs(self.kmall))['line.mb261']
    old = b''.join(with_version(datagram, 0) if kind(datagram) in ('#XMB', '#XMS') else datagram
                   for datagram in datagrams(preprocessed) if kind(datagram) != '#XMT')
    self.assertEqual(len(select(old, '#XMB', '#XMS')), 3)
    outputs = dict(self.outputs(old))
    for options, number in (['-OMXYcrRPH'], 2), (['-MA', '-OMXYzDE'], 3152):
      for name, data, written in (('old file', self.kmall, old), ('copy', self.kmall, outputs['copy.mb261']),
                                  ('preprocessed again', preprocessed, outputs['line.mb261']),
                                  ('underwater vehicle', submerged(self.kmall), submerged(old))):
        with self.subTest(options=options, name=name):
          expected, found = values(data, *options), values(written, *options)
          self.assertEqual([len(expected), len(found)], [number, number])
          for before, after in zip(expected, found):
            for i, (value_before, value) in enumerate(zip(before, after)):
              self.assertAlmostEqual(value_before, value, delta=0.000001 if i in (1, 2) else 0.01)

  def testPingWithoutSoundings(self):
    """A ping without any good sounding has no beams in a file of format 72: mblist lists it once, and without a depth."""
    second = select(self.kmall, '#MRZ')[2:]
    data = b''.join(datagram if datagram not in second else
                    datagram[:sounding(datagram, 0)] +
                    b''.join(with_bytes(datagram[sounding(datagram, i):sounding(datagram, i + 1)], 3, b'\2')  # rejected
                             for i in range(800)) + datagram[sounding(datagram, 800):] for datagram in datagrams(self.kmall))
    with tempfile.TemporaryDirectory() as directory:
      with open(os.path.join(directory, 'line.kmall'), 'wb') as f:
        f.write(data)
      good = self.run_program(directory, 'mblist', '-F261', '-Iline.kmall', '-MA', '-Oz')[0].split('\n')[:-1]
      self.assertEqual(len(good), 1594)
      self.run_program(directory, 'mbcopy', '-F261/72', '-Iline.kmall', '-Ocopy.mb72')
      for options, number in (['-OMXY'], 2), (['-OXYz'], 1), (['-MA', '-OXYz'], len(good)):
        with self.subTest(options=options):
          lines = self.run_program(directory, 'mblist', '-F72', '-Icopy.mb72', *options)[0].split('\n')[:-1]
          self.assertEqual(len(lines), number)
          self.assertEqual(len(set(lines)), number)

  def testPingNumberZero(self):
    """The ping number is 0 again after 65535, and can be 0 in the first ping of a file."""
    first = select(self.kmall, '#MRZ')[0][26:28]
    data = b''.join(with_bytes(datagram, 26, bytes(2)) if kind(datagram) == '#MRZ' and datagram[26:28] == first
                    else datagram for datagram in datagrams(self.kmall))
    before = dict(self.outputs(self.kmall))
    for output, written in self.outputs(data):
      with self.subTest(output=output):
        self.assertEqual(len(select(written, '#MRZ')), 4)
        self.assertEqual([datagram[22:] for datagram in select(written, '#XMS')],
                         [datagram[22:] for datagram in select(before[output], '#XMS')])

  def testLongTexts(self):
    """The installation and runtime parameters are a text of any length."""
    original = list(datagrams(self.kmall))
    before = dict(self.outputs(self.kmall))
    for name in '#IIP', '#IOP':
      changed = [kind(datagram) for datagram in original].index(name)
      datagram = original[changed]
      text = datagram[26:-4].rstrip(b'\0') + b'REMARK=' + bytes(i % 26 + 65 for i in range(9000)) + b','
      size = 26 + len(text) + 4
      longer = (struct.pack('<I', size) + datagram[4:20] + struct.pack('<H', size - 24) + datagram[22:26] + text +
                struct.pack('<I', size))
      for output, written in self.outputs(b''.join(original[:changed] + [longer] + original[changed + 1:])):
        with self.subTest(name=name, output=output):
          self.assertEqual(select(written, name), [longer])
          self.assert_datagrams(written, original)
          self.assertEqual(select(written, '#XMT', '#XMS'), select(before[output], '#XMT', '#XMS'))

  def testWrongSector(self):
    """A sounding with the number of a transmit sector that its ping does not have is a null beam. No other sounding
    changes."""
    def beams(data):
      with tempfile.TemporaryDirectory() as directory:
        with open(os.path.join(directory, 'line.mb261'), 'wb') as f:
          f.write(data)
        return self.run_program(directory, 'mblist', '-F261', '-Iline.mb261', '-MA', '-ON#zDE')[0].split('\n')
    before = {output: beams(written) for output, written in self.outputs(self.kmall)}
    for sector in 8, 200:  # the pings have the sectors 0 to 7
      data = b''.join(with_bytes(datagram, sounding(datagram, 100) + 2, bytes([sector]))
                      if kind(datagram) == '#MRZ' and datagram[29] == 0 else datagram  # the first swath of each ping
                      for datagram in datagrams(self.kmall))
      for output, written in self.outputs(data):
        with self.subTest(sector=sector, output=output):
          left = [line for line in before[output] if line.split()[1:2] != ['100']]
          self.assertEqual(len(left), len(before[output]) - 2)
          self.assertEqual(beams(written), left)
      self.assertEqual(self.messages(data).count('Dropping 1 soundings with a wrong transmit sector number'), 2)

  def testMissingInstallation(self):
    """In a file without installation parameters (#IIP) too, the corrections of mbpreprocess (#XMT, #XMS) are read back."""
    data = b''.join(datagram for datagram in datagrams(self.kmall) if kind(datagram) != '#IIP')
    preprocessed = dict(self.outputs(data))['line.mb261']
    copy = dict(self.outputs(preprocessed))['copy.mb261']
    self.assertEqual(len(select(copy, '#XMT')), 4)
    self.assertEqual(select(copy, '#XMT', '#XMS'), select(preprocessed, '#XMT', '#XMS'))

  def testLaterParameters(self):
    """Installation and runtime parameters and sound speed profiles are valid from their time on. The first ones of a file
    are read before all pings, later ones at their own time."""
    original = list(datagrams(self.kmall))
    second = [i for i, datagram in enumerate(original) if kind(datagram) == '#MRZ'][2]
    before = dict(self.outputs(self.kmall))
    for name in '#IIP', '#IOP', '#SVP':
      later = with_bytes(select(self.kmall, name)[0], 12, original[second][12:20])
      if name == '#SVP':
        points, = struct.unpack_from('<H', later, 22)
        for i in range(points):
          speed, = struct.unpack_from('<f', later, 48 + 20 * i + 4)
          later = with_bytes(later, 48 + 20 * i + 4, struct.pack('<f', speed + 40))
      for output, written in self.outputs(b''.join(original[:second] + [later] + original[second:])):
        with self.subTest(name=name, output=output):
          self.assertEqual([kind(datagram) for datagram in select(written, name, '#MRZ')],
                           [name, '#MRZ', '#MRZ', name, '#MRZ', '#MRZ'])
          self.assertEqual(select(written, '#XMT')[:2], select(before[output], '#XMT')[:2])

  def testChangedInstallation(self):
    """mbpreprocess uses the installation parameters at the start of a file for all of it, and says so if they change."""
    original = list(datagrams(self.kmall))
    second = [i for i, datagram in enumerate(original) if kind(datagram) == '#MRZ'][2]
    later = with_bytes(select(self.kmall, '#IIP')[0], 12, original[second][12:16] + struct.pack('<I', 250000000))
    time = datetime.datetime.fromtimestamp(struct.unpack_from('<I', later, 12)[0] + 0.25, datetime.timezone.utc)
    for changed in False, True:
      if changed:
        self.assertEqual(later.count(b'R=0.000;P=-0.020;'), 1)
        later = later.replace(b'R=0.000;P=-0.020;', b'R=1.000;P=-0.020;')
      with tempfile.TemporaryDirectory() as directory:
        with open(os.path.join(directory, 'line.kmall'), 'wb') as f:
          f.write(b''.join(original[:second] + [later] + original[second:]))
        messages = self.run_program(directory, 'mbpreprocess', '--input=line.kmall', '--format=261')[1]
      with self.subTest(changed=changed):
        (self.assertIn if changed else self.assertNotIn)(
            'Warning: the installation parameters in line.kmall change at\n%s' % time.strftime('%Y/%m/%d %H:%M:%S.%f'),
            messages)

  def testImpossibleSoundSpeed(self):
    """Points of the sound speed profile that the ocean cannot have are left out. An impossible sound speed at the sonar is
    replaced by that of the swath before, or by that of the profile."""
    def processed(data):
      with tempfile.TemporaryDirectory() as directory:
        with open(os.path.join(directory, 'line.kmall'), 'wb') as f:
          f.write(data)
        self.run_program(directory, 'mbpreprocess', '--input=line.kmall', '--format=261')
        self.run_program(directory, 'mbsvplist', '-F261', '-Iline.mb261', '-P')
        messages = self.run_program(directory, 'mbprocess', '-F261', '-Iline.mb261')[1]
        soundings, sidescan = [[[float(value) for value in line.split()] for line in
                                self.run_program(directory, 'mblist', '-F261', '-Ilinep.mb261', *options)[0].split('\n') if line]
                               for options in (['-MA', '-ON#z'], ['-NA', '-ON#D'])]
        return messages, soundings, sidescan
    _, expected, expected_sidescan = processed(self.kmall)
    profile, = select(self.kmall, '#SVP')
    points, = struct.unpack_from('<H', profile, 22)
    point = 48 + 20 * (points // 4)
    cases = [(('point', depth, speed), [profile], point, struct.pack('<ff', depth, speed))
             for depth, speed in ((100.0, 0.0), (100.0, 1.0), (100.0, -1500.0), (100.0, float('nan')), (100.0, 5000.0),
                                  (1e30, 1500.0))]
    # a last point deeper than the ocean extends the profile: here on the line through the last two points
    (depth, speed), (depth_last, speed_last) = [struct.unpack_from('<ff', profile, 48 + 20 * i) for i in (points - 2, points - 1)]
    speed += (15000.0 - depth) * (speed_last - speed) / (depth_last - depth)
    cases += [(('last point', 15000.0, speed), [profile], 48 + 20 * (points - 1), struct.pack('<ff', 15000.0, speed))]
    swaths = select(self.kmall, '#MRZ')
    cases += [(('sonar', speed, len(wrong)), wrong, 36 + 100, struct.pack('<f', speed))
              for speed in (0.0, 1.0, float('nan'), 5000.0) for wrong in (swaths[2:], swaths)]
    for case, wrong, position, new in cases:
      with self.subTest(case=case):
        messages, soundings, sidescan = processed(b''.join(with_bytes(datagram, position, new) if datagram in wrong else datagram
                                                           for datagram in datagrams(self.kmall)))
        self.assertEqual('ignored because these values are not possible' in messages, case[0] == 'point')
        self.assertEqual([sounding[:2] for sounding in soundings], [sounding[:2] for sounding in expected])
        for before, after in zip(expected, soundings):
          self.assertAlmostEqual(before[2], after[2], delta=0.1)  # m
        self.assertAlmostEqual(len(sidescan), len(expected_sidescan), delta=0.001 * len(expected_sidescan))
        self.assertAlmostEqual(max(abs(pixel[2]) for pixel in sidescan), max(abs(pixel[2]) for pixel in expected_sidescan),
                               delta=5.0)  # m
    with self.subTest(case='no point'), self.assertRaises(subprocess.CalledProcessError) as raised:
      processed(b''.join(with_bytes(datagram, 48, bytes(len(datagram) - 52)) if kind(datagram) == '#SVP' else datagram
                         for datagram in datagrams(self.kmall)))
    self.assertIn(b'Unable to read data from SVP file', raised.exception.stderr)

  def testOutputNotWritable(self):
    """An output file that cannot be opened is an error with a message and an exit status."""
    with tempfile.TemporaryDirectory() as directory:
      with open(os.path.join(directory, 'line.kmall'), 'wb') as f:
        f.write(self.kmall)
      for command in (('mbcopy', '-F261/261', '-Iline.kmall', '-Omissing/line.mb261'),
                      ('mbcopy', '-F261/71', '-Iline.kmall', '-Omissing/line.mb71'),
                      ('mbpreprocess', '--input=line.kmall', '--format=261', '--output-directory=missing')):
        with self.subTest(command=command), self.assertRaises(subprocess.CalledProcessError) as raised:
          self.run_program(directory, *command)
        self.assertIn(b'Unable to open file', raised.exception.stderr)

  @unittest.skipIf(os.name == 'nt', 'programs find their libraries with PATH on Windows')
  def testMissingMbinfo(self):
    """mbpreprocess and mbprocess make the .inf file with mbinfo: they say so if that is not possible."""
    with tempfile.TemporaryDirectory() as directory:
      with open(os.path.join(directory, 'line.kmall'), 'wb') as f:
        f.write(self.kmall)
      preprocess = 'mbpreprocess', '--input=line.kmall', '--format=261'
      self.assertNotIn('mbinfo failed', self.run_program(directory, *preprocess)[1])
      self.run_program(directory, 'mbset', '-F261', '-Iline.mb261', '-PDRAFTMODE:1', '-PDRAFTOFFSET:0.0')
      for command in preprocess, ('mbprocess', '-F261', '-Iline.mb261'):
        result = subprocess.run([os.path.join(self.programs, command[0])] + list(command[1:]), cwd=directory, check=True,
                                env=dict(os.environ, PATH=directory), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                timeout=60)
        with self.subTest(command=command):
          self.assertIn(b'the program mbinfo failed or was not found', result.stderr)


if __name__ == '__main__':
  unittest.main()
