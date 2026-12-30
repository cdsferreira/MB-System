/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_stress_test.cc  26/12/2026
 *
 *    Copyright (c) 2026 by
 *    Christian dos Santos Ferreira
 *      MARUM
 *      University of Bremen
 *      Bremen Germany
 *    David W. Caress (caress@mbari.org)
 *      Monterey Bay Aquarium Research Institute
 *      Moss Landing, California, USA
 *    Dale N. Chayes
 *      Center for Coastal and Ocean Mapping
 *      University of New Hampshire
 *      Durham, New Hampshire, USA
 *
 *    MB-System was created by Caress and Chayes in 1992 at the
 *      Lamont-Doherty Earth Observatory
 *      Columbia University
 *      Palisades, NY 10964
 *
 *    See README.md file for copying and redistribution conditions.
 *--------------------------------------------------------------------*/
/* Tries to bring the Hub down. Arguments: kind, seed, seconds (or size), scripts...
 *   runs    random actions while harmless scripts run, crash, are killed or ask something
 *   damage  scripts and layout files with random damage
 *   size    a script with as many steps as given: opened, changed and run
 *   flood   programs that write much, lines without end, and bytes that are no text
 *   soak    a working day in short: open, look at steps, edit, undo, run, over and over, while the memory is
 *           recorded; with an even seed in a new window each time
 *   repeat  many runs, one after the other: no files left open, memory does not grow
 * Without QT_QPA_PLATFORM=offscreen, runs draws in real windows, on all screens. They close by themselves.
 * The scripts it runs hold only harmless commands and run in a temporary folder. */
#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <dirent.h>
#include <sys/resource.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#endif

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QUndoStack>
#include <QWheelEvent>

#include "hub_canvas.h"
#include "hub_options.h"
#include "hub_output.h"
#include "hub_widget.h"
#include "hub_window.h"
#include "mbhub_stand_ins.h"

using namespace hub;

static int failures = 0;
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

static int openFiles() {
#ifdef _WIN32 // with events, threads and other things that also have to be closed
  DWORD handles = 0;
  return GetProcessHandleCount(GetCurrentProcess(), &handles) ? int(handles) : 0;
#else
  int n = 0;
  if (DIR *d = opendir("/dev/fd")) {
    while (readdir(d))
      n++;
    closedir(d);
  }
#ifdef __linux__ // without the event handle that Qt opens for each thread: how many threads of the pools live is chance
  if (DIR *d = opendir("/proc/self/task")) {
    while (readdir(d))
      n--;
    closedir(d);
  }
#endif
  return n;
#endif
}

/* the memory in use now, in kB */
static long memoryInUse() {
#ifdef __APPLE__
  task_vm_info_data_t info;
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
    return long(info.phys_footprint / 1024);
#elif defined(_WIN32)
  PROCESS_MEMORY_COUNTERS m;
  if (GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m)))
    return long(m.PagefileUsage / 1024);
#else
  if (FILE *f = fopen("/proc/self/statm", "r")) {
    long size = 0, resident = 0;
    const int n = fscanf(f, "%ld %ld", &size, &resident);
    fclose(f);
    if (n == 2)
      return resident * (sysconf(_SC_PAGESIZE) / 1024);
  }
#endif
  return 0;
}

/* counts what is really drawn */
class PaintCounter : public QObject {
public:
  int paints = 0;
  bool eventFilter(QObject *, QEvent *event) override {
    paints += event->type() == QEvent::Paint;
    return false;
  }
};

static void write(const QString &path, const QByteArray &data) {
  QFile f(path);
  CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(data) == data.size());
}

/* runs what is open to its end; false: it did not end in time */
static bool runToEnd(HubWidget &hub, int milliseconds) {
  QEventLoop loop;
  QObject::connect(hub.runner(), &Runner::finished, &loop, &QEventLoop::quit);
  bool late = false;
  QTimer::singleShot(milliseconds, &loop, [&] {
    late = true;
    loop.quit();
  });
  if (!hub.run(0, int(hub.workflow().nodes().size()) - 1))
    return false;
  loop.exec();
  return !late;
}

static const char *kHarmless[] = {
    "echo one", "echo 'two words' > a.txt", "cat a.txt", "sleep 0.05", "sleep 0.3", "false", "true", "sh -c 'kill -SEGV $$'", "sh -c 'exit 3'",
    "sh -c 'kill -ABRT $$' | cat", "printf '\\033[31mred\\033[0m\\033]0;title'", "printf 'no end of line'", "head -c 3000 /dev/urandom", "sleep 20",
    "read -p 'yes or no? ' yn", "cd .", "mkdir -p sub", "exit 2", "exit", "A=5", "echo $A", "set -e", "for i in 1 2 3; do echo $i; done",
    "sleep 1 &", "echo 'Program <x> Terminated'", "trap '' TERM", "exec 1>&-", "exec 8<&-", "kill -9 $$", "kill -STOP $$", "seq 1 2000", "stty -echo",
    "mbgrid -Eabc -I nothing", "mbinfo -I a.mb59", "printf '\\r%s' 1 2 3 4", "wait", "(sleep 0.2; echo late) &", "exec 9>&-", "unset PWD", "# only a note"};

static void runs(uint seed, int seconds) {
  QRandomGenerator r(seed);
  QTemporaryDir dir;
  const QString path = dir.filePath("s.cmd");
  auto script = [&] {
    QByteArray t = "#!/bin/bash\n";
    for (int k = 1 + r.bounded(12); k > 0; k--)
      t += QByteArray(kHarmless[r.bounded(int(std::size(kHarmless)))]) + "\n";
    return t;
  };
  PaintCounter painted;
  auto window = std::make_unique<HubWindow>();
  HubWidget *hub = window->hub();
  hub->canvas()->viewport()->installEventFilter(&painted);
  window->show();
  QString error;
  int actions = 0, started = 0, ended = 0, windows = 1, killed = 0;
  auto watch = [&] { QObject::connect(hub->runner(), &Runner::finished, hub, [&] { ended++; }); };
  watch();
  QTimer closer; // no question stays open
  QObject::connect(&closer, &QTimer::timeout, [&] {
    if (QWidget *w = QApplication::activePopupWidget())
      w->close();
    else if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
      d->reject();
  });
  closer.start(1);
  QElapsedTimer clock, since;
  clock.start();
  since.start();
  while (clock.elapsed() < seconds * 1000) {
    actions++;
    const int nodes = int(hub->workflow().nodes().size());
    Canvas *c = hub->canvas();
    auto some = [&] {
      QVector<int> s;
      for (int i = 0; i < nodes; i++)
        if (r.bounded(3) == 0)
          s << i;
      return s;
    };
    const bool was = hub->isRunning();
    switch (r.bounded(34)) {
    case 0: case 1:
      if (!was) {
        write(path, script());
        CHECK(hub->openScript(path, &error));
      }
      else
        CHECK(!hub->openScript(path, &error));
      break;
    case 2: hub->runAll(); break;
    case 3: hub->runFromSelected(); break;
    case 4: hub->runSelected(); break;
    case 5: hub->run(some()); break;
    case 6: if (r.bounded(3) == 0) hub->stop(); break;
    case 7: hub->runner()->sendInput(r.bounded(2) ? "yes\n" : "\x04\x03 x\n"); break;
    case 8: hub->undo(); break;
    case 9: hub->redo(); break;
    case 10: c->selectNodes(some()); break;
    case 11: c->selectNode(r.bounded(nodes + 2) - 1); break;
    case 12: hub->deleteSelected(); break;
    case 13: hub->duplicateSelected(); break;
    case 14: hub->moveSelected(r.bounded(2) ? 1 : -1); break;
    case 15: hub->addStep(r.bounded(nodes + 1) - 1, kHarmless[r.bounded(int(std::size(kHarmless)))]); break;
    case 16: c->arrange(); c->fitAll(); break;
    case 17: c->setFollowsRun(r.bounded(2)); break;
    case 18: hub->findChild<QCheckBox *>()->setChecked(r.bounded(2)); break;
    case 19: window->resize(300 + r.bounded(1200), 200 + r.bounded(900)); break;
    case 20: { // Shift and mouse, also outside of the window
      for (QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseMove, QEvent::MouseButtonRelease}) {
        const QPoint at(r.bounded(1400) - 100, r.bounded(900) - 100);
        QMouseEvent e(t, at, c->viewport()->mapToGlobal(at), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, r.bounded(2) ? Qt::ShiftModifier : Qt::NoModifier);
        QApplication::sendEvent(c->viewport(), &e);
      }
      break;
    }
    case 21: // someone kills a program of the run
      if (was && r.bounded(4) == 0) {
        killed++;
        QProcess::execute("pkill", {r.bounded(2) ? "-KILL" : "-SEGV", "-P", QString::number(QCoreApplication::applicationPid())});
      }
      break;
    case 22: // the window goes away in the middle of everything
      if (r.bounded(8) == 0) {
        window = std::make_unique<HubWindow>();
        hub = window->hub();
        hub->canvas()->viewport()->installEventFilter(&painted);
        window->show();
        watch();
        windows++;
        started = ended = 0;
      }
      break;
    case 23: hub->newScript("echo new\nsleep 0.1\n"); break;
    case 24: { // the wheel zooms or scrolls
      const QPoint at(r.bounded(300), r.bounded(200));
      QWheelEvent e(at, c->viewport()->mapToGlobal(at), {}, QPoint(0, r.bounded(1200) - 600), Qt::NoButton, r.bounded(2) ? Qt::ControlModifier : Qt::NoModifier,
                    Qt::NoScrollPhase, false);
      QApplication::sendEvent(c->viewport(), &e);
      break;
    }
    case 28: hub->switchSelected(); break;
    case 29: hub->runChangedSteps(); break;
    case 30: r.bounded(3) ? hub->checkFiles() : hub->setSimple(r.bounded(2)); break;
    case 33: hub->runNow(); break;
    case 31: hub->setKeepsRecords(r.bounded(4) != 0); break;
    case 32:
      for (QTabWidget *t : hub->findChildren<QTabWidget *>())
        t->setCurrentIndex(r.bounded(t->count()));
      break;
    case 25:
      for (QTabWidget *t : hub->findChildren<QTabWidget *>())
        t->setCurrentIndex(r.bounded(t->count()));
      break;
    case 26: { // to another place, also on another screen
      const auto screens = QGuiApplication::screens();
      const QRect s = screens[r.bounded(int(screens.size()))]->availableGeometry();
      window->move(s.x() + r.bounded(s.width() / 2), s.y() + r.bounded(s.height() / 2));
      break;
    }
    case 27: // "stay on top" makes a new native window
      if (r.bounded(4) == 0)
        for (QAction *a : window->findChildren<QAction *>())
          if (a->isCheckable() && a->text().remove('&').contains("on top", Qt::CaseInsensitive))
            a->trigger();
      break;
    }
    started += !was && hub->isRunning();
    QElapsedTimer pause;
    pause.start();
    const int wait = r.bounded(4) ? 0 : r.bounded(40);
    do
      QApplication::processEvents(QEventLoop::AllEvents, 5);
    while (pause.elapsed() < wait);
    if (!hub->isRunning())
      since.restart();
    else if (since.elapsed() > 2500) { // sleep 20, a question, a stopped bash
      hub->stop();
      QElapsedTimer s;
      s.start();
      while (hub->isRunning() && s.elapsed() < 9000)
        QApplication::processEvents(QEventLoop::AllEvents, 20);
      if (hub->isRunning()) {
        printf("seed %u: the run does not stop:\n%s\n", seed, qPrintable(hub->workflow().text()));
        failures++;
        break;
      }
    }
    if (!hub->isRunning())
      for (int i = 0; i < hub->workflow().nodes().size(); i++)
        if (hub->result(i).state == NodeState::Running || hub->result(i).state == NodeState::Waiting) {
          printf("seed %u: step %d is shown as running, but nothing runs:\n%s\n", seed, i + 1, qPrintable(hub->workflow().text()));
          failures++;
        }
    if (failures)
      break;
  }
  if (hub->isRunning())
    hub->stop();
  window.reset();
  printf("runs, seed %u: %d actions, %d runs in the last window, %d ended, %d windows, %d times killed, drawn %d times on %d screens (%s)\n", seed, actions, started,
         ended, windows, killed, painted.paints, int(QGuiApplication::screens().size()), qPrintable(QGuiApplication::platformName()));
  CHECK(painted.paints > 0);
}

static void damage(uint seed, int seconds, const QStringList &scripts) {
  QRandomGenerator r(seed);
  QTemporaryDir dir;
  const QString path = dir.filePath("d.cmd"), layout = layoutPath(path);
  QVector<QByteArray> good;
  for (const QString &s : scripts) {
    QFile f(s);
    CHECK(f.open(QIODevice::ReadOnly));
    good << f.readAll();
  }
  static const QByteArray bits[] = {"'", "\"", "`", "$(", ")", "${", "}", "\\", "\n", "\r\n", "\\\n", "<<EOF\n", "EOF\n", "<<<", "if ", "fi\n", "do\n", "done\n", "case x in ", ";;",
                                    "{", "}", "((", "[[", "&", "|", ";", "#", "\t", " ", "*", "~", "=", "A=", "> ", "< ", "2>&1", "\xc3\xa4", "\xf0\x9f\x8c\x8a", "\xef\xbf\xbd", "-", "--",
                                    "-I", "--input=", "mbgrid ", "mbm_grdplot ", "function f() {", "esac\n", "$'\\x", "\xee\x80\x80", "$1", "mbset -P", "#off# ", "\n#off# ", QByteArray(3000, 'x'), QByteArray(1, '\0')};
  HubWidget hub;
  hub.resize(900, 600);
  hub.show();
  QElapsedTimer clock, one;
  clock.start();
  int files = 0, refused = 0;
  qint64 longest = 0;
  QString error;
  while (clock.elapsed() < seconds * 1000 && !failures) {
    QByteArray t = good[r.bounded(int(good.size()))];
    for (int k = r.bounded(12); k >= 0 && !t.isEmpty(); k--) {
      const int at = r.bounded(int(t.size())), much = qMin(int(t.size()) - at, 1 + r.bounded(r.bounded(4) ? 6 : 600));
      switch (r.bounded(6)) {
      case 0: t.remove(at, much); break;
      case 1: t.insert(at, bits[r.bounded(int(std::size(bits)))]); break;
      case 2: t.insert(at, t.mid(r.bounded(int(t.size())), much)); break;
      case 3: t[at] = char(r.bounded(256)); break;
      case 4: t.truncate(at); break;
      case 5: t.replace(at, much, bits[r.bounded(int(std::size(bits)))]); break;
      }
    }
    write(path, t);
    if (r.bounded(3) == 0) { // the file with the positions
      QByteArray j = hub.workflow().layoutJson();
      static const QByteArray odd[] = {"1e999", "-1e308", "null", "\"x\"", "[]", "{}", "-1", "1e15", "true"};
      for (int k = r.bounded(5); k >= 0 && !j.isEmpty(); k--) {
        const int at = r.bounded(int(j.size()));
        int from = at;
        while (from < j.size() && !isdigit(uchar(j[from])))
          from++;
        int to = from;
        while (to < j.size() && (isdigit(uchar(j[to])) || j[to] == '.'))
          to++;
        if (r.bounded(4))
          j.replace(from, to - from, odd[r.bounded(int(std::size(odd)))]);
        else
          j.truncate(at);
      }
      write(layout, j);
    }
    else
      QFile::remove(layout);
    files++;
    one.start();
    if (!hub.openScript(path, &error)) {
      refused++;
      CHECK(!error.isEmpty());
      continue;
    }
    t.replace("\r\n", "\n"); // the only change: bash cannot read the line ends of Windows
    if (hub.workflow().text().toUtf8() != t) {
      printf("seed %u: the text is changed by reading it\n", seed);
      failures++;
    }
    const int n = int(hub.workflow().nodes().size());
    for (int k = 0; k < 4 && n; k++) {
      hub.canvas()->selectNode(r.bounded(n));
      switch (r.bounded(6)) {
      case 5: hub.switchSelected(); break;
      case 0: hub.moveSelected(1); break;
      case 1: hub.duplicateSelected(); break;
      case 2: hub.deleteSelected(); break;
      case 3: hub.addStep(-1, "mbgrid -I x"); break;
      case 4: hub.replaceSelected("mbprocess"); break;
      }
      if (hub.workflow().nodes().isEmpty())
        break;
      for (int i = 0; i < hub.workflow().nodes().size(); i++) {
        hub.workflow().problems(i);
        hub.workflow().missingFiles(i, stepRange(0, int(hub.workflow().nodes().size()) - 1), dir.path());
      }
      if (hub.workflow().nodes().size() != n)
        break;
    }
    while (hub.undoStack()->canUndo())
      hub.undo();
    if (hub.workflow().text().toUtf8() != t) {
      printf("seed %u: undo does not give the script back\n", seed);
      failures++;
    }
    QApplication::processEvents();
    if (one.elapsed() > longest)
      longest = one.elapsed();
    if (failures)
      write(QDir::tempPath() + "/mbhub_stress_failure.cmd", t);
  }
  printf("damage, seed %u: %d files, %d refused with a message, the longest took %lld ms\n", seed, files, refused, longest);
}

static void size(int steps) {
  QTemporaryDir dir;
  QByteArray t = "#!/bin/bash\n";
  for (int i = 0; i < steps; i++)
    t += i % 4 == 0   ? "echo step " + QByteArray::number(i) + "\n"
         : i % 4 == 1 ? "echo x > f" + QByteArray::number(i) + ".txt\n"
         : i % 4 == 2 ? "cat f" + QByteArray::number(i - 1) + ".txt\n"
                      : QByteArray("true \\\n  a \\\n  b\n");
  write(dir.filePath("big.cmd"), t);
  /* the same number of steps with files between them */
  QByteArray m;
  for (int i = 0; i < steps / 2; i++)
    m += "mbgrid -I datalist.mb-1 -O g" + QByteArray::number(i) + "\nmbm_grdplot -I g" + QByteArray::number(i) + ".grd -O p" + QByteArray::number(i) + "\n";
  write(dir.filePath("mb.cmd"), m);
  HubWidget hub;
  hub.resize(1200, 800);
  hub.show();
  QString error;
  QElapsedTimer clock;
  auto took = [&](const char *what) {
    QApplication::processEvents();
    printf("%d steps: %-28s %6lld ms\n", steps, what, clock.restart());
  };
  clock.start();
  CHECK(hub.openScript(dir.filePath("mb.cmd"), &error) && hub.workflow().nodes().size() == steps / 2 * 2);
  took("open, with files");
  hub.canvas()->selectNode(steps / 2);
  took("select one");
  hub.duplicateSelected();
  took("duplicate one");
  hub.undo();
  took("undo");
  hub.canvas()->selectNodes(stepRange(0, steps / 2 * 2 - 1));
  took("select all");
  CHECK(!hub.run(0, steps / 2 * 2 - 1)); // datalist.mb-1 is not there
  took("checks before a run");
  CHECK(hub.openScript(dir.filePath("big.cmd"), &error) && hub.workflow().nodes().size() == steps);
  took("open");
  CHECK(runToEnd(hub, 200000));
  took("run");
  for (int i = 0; i < steps; i++)
    if (hub.result(i).state != NodeState::Done) {
      printf("step %d: %s\n", i + 1, qPrintable(hub.result(i).message));
      failures++;
      break;
    }
}

static void flood(int megabytes) {
  QTemporaryDir dir;
  const QByteArray much = QByteArray::number(megabytes) + "000000";
  const QByteArray scripts[] = {"yes 'a line of the output of a program' | head -c " + much + "\necho end\n",
                                "head -c " + much + " /dev/zero | tr '\\0' x\necho end\n",     // one line
                                "head -c " + much + " /dev/zero | tr '\\0' '\\r'\necho end\n", // a progress display
                                "head -c " + much + " /dev/zero | tr '\\0' '\\033'\necho end\n",
                                "head -c " + much + " /dev/urandom\necho end\n", "head -c " + much + " /dev/zero\necho end\n"};
  HubWidget hub;
  hub.show();
  QString error;
  for (const QByteArray &s : scripts) {
    write(dir.filePath("f.cmd"), s);
    CHECK(hub.openScript(dir.filePath("f.cmd"), &error));
    QElapsedTimer clock, beat;
    clock.start();
    beat.start();
    qint64 stuck = 0; // the longest time in which the window did not react
    QTimer t;
    QObject::connect(&t, &QTimer::timeout, [&] {
      stuck = qMax(stuck, beat.restart());
    });
    t.start(10);
    const bool ended = runToEnd(hub, 60000);
    stuck = qMax(stuck, beat.elapsed());
    CHECK(ended);
    if (!ended) {
      hub.stop();
      while (hub.isRunning())
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS m = {};
    GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m));
    const long mb = long(m.PeakWorkingSetSize / 1000000);
#else
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
#ifdef Q_OS_MACOS
    const long mb = u.ru_maxrss / 1000000;
#else
    const long mb = u.ru_maxrss / 1000;
#endif
#endif
    printf("flood %-60s %5lld ms, no reaction for %5lld ms, %6d letters kept, at most %ld MB\n", s.left(60).replace('\n', ' ').constData(), clock.elapsed(), stuck,
           int(hub.output()->text().size()), mb);
    if (ended)
      CHECK(hub.result(1).state == NodeState::Done && stuck < 5000);
  }
}

static void soak(uint seed, int seconds, const QStringList &scripts) {
  QTemporaryDir dir;
  write(dir.filePath("run.cmd"), "#!/bin/bash\nA=5\nseq 1 3000\nsleep 0.2\necho $A > a.txt\ncat a.txt\nprintf '\\r%s' 1 2 3\nhead -c 3000 /dev/urandom\nsleep 0.2\n"
                                 "sh -c 'kill -SEGV $$'\necho end\n");
  std::unique_ptr<HubWindow> window;
  QVector<long> memory; // each minute, or ten times in a short test
  QElapsedTimer clock;
  clock.start();
  const qint64 each = qMin(60000, seconds * 100);
  int rounds = 0;
  QString error;
  while (clock.elapsed() < seconds * 1000 && !failures) {
    if (!window || seed % 2 == 0) {
      window = std::make_unique<HubWindow>();
      window->resize(1200, 800);
      window->show();
    }
    HubWidget &hub = *window->hub();
    if (!scripts.isEmpty()) { // look at a script and change it
      CHECK(hub.openScript(scripts[rounds % scripts.size()], &error));
      const int n = int(hub.workflow().nodes().size());
      for (int i = 0; i < n; i += 1 + n / 10) {
        hub.canvas()->selectNode(i);
        QApplication::processEvents();
      }
      hub.duplicateSelected();
      hub.moveSelected(-1);
      hub.addStep(0, "mbgrid -I x -O y");
      hub.deleteSelected();
      while (hub.undoStack()->canUndo())
        hub.undo();
      hub.canvas()->arrange();
      hub.canvas()->fitAll();
      QApplication::processEvents();
    }
    CHECK(hub.openScript(dir.filePath("run.cmd"), &error));
    CHECK(runToEnd(hub, 20000));
    const int last = int(hub.workflow().nodes().size()) - 1;
    CHECK(hub.result(last - 1).state == NodeState::Failed && hub.result(last).state != NodeState::Done);
    rounds++;
    if (clock.elapsed() >= each * (memory.size() + 1)) {
      memory << memoryInUse();
      printf("%5lld s, %5d rounds: %7.1f MB, %d files open\n", clock.elapsed() / 1000, rounds, memory.back() / 1000.0, openFiles());
    }
  }
  if (memory.size() < 9)
    return;
  /* the largest of the last third against that of the second one */
  const int third = int(memory.size()) / 3;
  const long middle = *std::max_element(memory.begin() + third, memory.begin() + 2 * third), end = *std::max_element(memory.end() - third, memory.end());
  printf("soak: %d rounds, at most %.1f MB in the second third, %.1f MB in the last one\n", rounds, middle / 1000.0, end / 1000.0);
  if (seconds >= 600) // before that the caches still fill
    CHECK(end < middle + middle / 20 + 3000);
}

static void repeat(int times) {
  QTemporaryDir dir;
  write(dir.filePath("r.cmd"), "echo one\nsh -c 'kill -SEGV $$'\nsleep 5\n");
  HubWidget hub;
  hub.show();
  QString error;
  CHECK(hub.openScript(dir.filePath("r.cmd"), &error));
  int before = 0;
  for (int i = 0; i < times; i++) {
    if (i % 3 == 0) { // stopped in the middle
      CHECK(hub.run({0, 2}));
      QTimer::singleShot(i % 40, &hub, &HubWidget::stop);
      QElapsedTimer t;
      t.start();
      while (hub.isRunning() && t.elapsed() < 8000)
        QApplication::processEvents(QEventLoop::AllEvents, 10);
      CHECK(!hub.isRunning());
    }
    else
      CHECK(runToEnd(hub, 10000) && hub.result(1).state == NodeState::Failed);
    if (i == 10)
      before = openFiles();
  }
  QApplication::processEvents();
  printf("repeat: %d runs, %d files open after 10 runs, %d at the end\n", times, before, openFiles());
  CHECK(openFiles() <= before + 2);
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 4) {
    printf("usage: %s runs|damage|size|flood|soak|repeat seed number [scripts]\n", argv[0]);
    return 1;
  }
  QApplication app(argc, argv);
  if (!canRun()) {
    printf("skipped: no bash\n");
    return 77;
  }
  QTemporaryDir settings; // not the settings of the person
  qputenv("MBHUB_SETTINGS", settings.filePath("settings.ini").toLocal8Bit());
  const QByteArray kind = argv[1];
  const int number = atoi(argv[3]);
  QTimer::singleShot((kind == "runs" || kind == "damage" || kind == "soak" ? number + 40 : 400) * 1000, [] {
    printf("no end\n");
    _Exit(2);
  });
  if (kind == "runs")
    runs(uint(atoi(argv[2])), number);
  else if (kind == "damage")
    damage(uint(atoi(argv[2])), number, app.arguments().mid(4));
  else if (kind == "size")
    size(number);
  else if (kind == "soak")
    soak(uint(atoi(argv[2])), number, app.arguments().mid(4));
  else if (kind == "flood")
    flood(number);
  else
    repeat(number);
  printf("%d failures\n", failures);
  return failures != 0;
}
