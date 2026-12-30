/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_run_test.cc  26/12/2026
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
/* Runs small scripts: order, settings, folders, errors, questions, stop. */
#include <cstdio>
#include <cstdlib>
#include <functional>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include "hub_runner.h"
#include "mbhub_stand_ins.h"

static int failures = 0;
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

using namespace hub;

static Catalog cat;

struct Result {
  bool started = false, success = false, stopped = false;
  QString output, order, error;
  QVector<NodeResult> nodes;
};

static Result run(const QString &text, const QString &folder, int first = 0, bool stop_at_error = true,
                  const std::function<void(Runner &, const QString &)> &on_output = {}, const QVector<int> &steps = {}) {
  const Workflow w = Workflow::fromText(text, cat);
  Runner r;
  Result x;
  x.nodes.resize(w.nodes().size());
  QEventLoop loop;
  QObject::connect(&r, &Runner::output, [&](const QString &t) {
    x.output += t;
    if (on_output)
      on_output(r, x.output);
  });
  QObject::connect(&r, &Runner::nodeStarted, [&](int n) { x.order += QString("%1 ").arg(n); });
  QObject::connect(&r, &Runner::nodeFinished, [&](int n, const NodeResult &q) { x.nodes[n] = q; });
  QObject::connect(&r, &Runner::finished, [&](bool success, bool stopped) {
    x.success = success;
    x.stopped = stopped;
    loop.quit();
  });
  x.started = r.start(w, steps.isEmpty() ? stepRange(first, w.nodes().size() - 1) : steps, folder, stop_at_error, &x.error);
  if (x.started)
    loop.exec();
  return x;
}

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QTimer::singleShot(40000, [] {
    printf("no end after 40 s\n");
    fflush(stdout);
    _Exit(2);
  });
  QTemporaryDir dir;
  const QString d = dir.path();
  CHECK(cat.load());
  if (!canRun()) {
    printf("skipped: no bash\n");
    return 77;
  }

  { /* only some steps: settings and cd count, the others do not run; in the order of the script */
    const Result x = run("A=1\necho a$A\nmkdir sub\nA=2\ncd sub\necho b$A\necho c\npwd\nA=3\necho d$A\n", d, 0, true, {}, {5, 0, 1, 3, 3});
    CHECK(x.started && x.success && x.order == "0 1 3 5 ");
    CHECK(x.output.contains("a1") && x.output.contains("b2") && !x.output.contains("d3") && x.output.trimmed().endsWith("/sub"));
    CHECK(x.nodes[4].state == NodeState::None && x.nodes[6].state == NodeState::None);
    CHECK(!run("echo a\n", d, 0, true, {}, {0, 1}).started && !run("echo a\n", d, 0, true, {}, {-1}).started);
  }
  /* the first byte of a character without the rest: the report after it must arrive */
  for (const char *odd : {"\\303", "\\342", "\\342\\202", "\\360\\237\\214", "M\\374", "\\033", "\\033[", "\\033]"}) {
    const Result x = run(QString("printf '%1'; sleep 0.05\necho next\n").arg(odd), d, 0, false);
    CHECK(x.success && x.nodes[0].state == NodeState::Done && x.nodes[2].state == NodeState::Done && x.output.contains("next"));
  }
  CHECK(run("(printf 'Gr\\303'; sleep 0.05; printf '\\274n')\n", d).output.contains(QString::fromUtf8("Gr\xc3\xbcn")));
  /* programs that crash: by themselves, in a script, in a pipe, in the background */
  const char *signals_[][2] = {{"SEGV", "segmentation fault"}, {"BUS", "bus error"}, {"ABRT", "aborted"}, {"FPE", "arithmetic"}, {"ILL", "illegal"}, {"KILL", "killed"}};
  for (const auto &s : signals_) {
    const QString crash = QString("sh -c 'echo working; kill -%1 $$'").arg(s[0]);
    const Result x = run(crash + "\necho after\n", d);
    CHECK(!x.success && x.nodes[0].state == NodeState::Failed && x.nodes[0].message.contains(s[1]) && x.nodes[1].state == NodeState::None);
    CHECK(x.output.contains("working"));
    const Result y = run(crash + "\necho after\n", d, 0, false);
    CHECK(y.nodes[0].state == NodeState::Failed && y.nodes[1].state == NodeState::Done && y.output.contains("after"));
  }
  {
    QFile f(d + "/inner.cmd");
    CHECK(f.open(QIODevice::WriteOnly));
    f.write("sh -c 'kill -SEGV $$'\necho the script goes on\n");
    f.close();
    Result x = run("bash inner.cmd\necho after\n", d);
    CHECK(x.nodes[0].state == NodeState::Failed && x.nodes[0].exit_code == 0 && x.nodes[0].message.contains("a program crashed (segmentation fault)"));
    CHECK(x.nodes[1].state == NodeState::None);
    x = run("sh -c 'kill -SEGV $$' | cat\necho after\n", d);
    CHECK(x.nodes[0].state == NodeState::Failed && x.nodes[0].message.contains("segmentation") && x.nodes[1].state == NodeState::None);
    CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("echo 'ERROR: Caught signal number 11 (Segmentation fault: 11) at'\n");
    f.close();
    x = run("bash inner.cmd\necho after\n", d); // as GMT says it
    CHECK(x.nodes[0].state == NodeState::Failed && x.nodes[0].message.contains("(segmentation fault)"));
    x = run("echo '--: Data not processed - out of date - locked: '\necho '--: Data not processed - up to date - unlocked: '\n", d);
    CHECK(x.success && x.nodes[0].state == NodeState::Warning && x.nodes[0].message.contains("one file that is locked") && x.nodes[1].state == NodeState::Done);
    x = run("sh -c 'kill -SEGV $$' | grep nothing\necho after\n", d);
    CHECK(x.nodes[0].state == NodeState::Failed && x.nodes[0].message.contains("segmentation"));
    x = run("yes | head -1\necho after\n", d); // yes ends with a signal, as it should
    CHECK(x.success && x.nodes[0].state == NodeState::Done);
    x = run("sh -c 'kill -SEGV $$' &\nsleep 2\necho after\n", d);
    CHECK(x.success && x.nodes[1].state == NodeState::Warning && x.nodes[1].message.contains("background") && x.nodes[2].state == NodeState::Done);
    x = run("set -e\nsh -c 'kill -SEGV $$'\necho after\n", d);
    CHECK(x.nodes[1].state == NodeState::Failed && x.nodes[1].message.contains("segmentation") && x.nodes[2].state == NodeState::None);
  }

  Result r = run("A=one\necho \"$A\"; echo two # note\n# echo no\nprintf 'x%sy\\n' \"$A\"\n", d);
  CHECK(r.success && r.order == "0 1 2 " && r.output == "one\ntwo\nxoney\n");

  r = run("mkdir -p sub\ncd sub\npwd\nf() { echo \"f $1\"; }\nf 3\n", d);
  CHECK(r.success && r.output.contains("/sub\nf 3\n"));
  r = run("mkdir -p sub\ncd sub\nA=5\nf() { echo \"f $1\"; }\npwd\nf $A\n", d, 3); // starts in the middle
  CHECK(r.success && r.order == "3 4 " && r.output.contains("/sub\nf 5\n"));

  r = run("echo a\nfalse\necho b\n", d);
  CHECK(!r.success && r.order == "0 1 " && r.nodes[1].state == NodeState::Failed && r.nodes[2].state == NodeState::None);
  /* a plot viewer that the script left in the background stays open */
  r = run("bash -c 'sleep 0.6; echo open > viewer' &\necho end\n", d);
  CHECK(r.success && !QFile::exists(d + "/viewer"));
  QThread::msleep(1500);
  CHECK(QFile::exists(d + "/viewer"));
  /* tidying up does not stop a run: no lock files to remove, for instance */
  r = run("echo a\nrm *.lck\necho b\n", d);
  CHECK(r.success && r.order == "0 1 2 " && r.nodes[1].state == NodeState::Warning && r.nodes[1].exit_code != 0);
  r = run("read -p 'go on? ' x < /dev/null\ncase no in\n yes ) echo ok;;\n no ) echo exiting; exit;;\nesac\necho b\n", d, 1);
  CHECK(r.nodes[1].state == NodeState::Warning && r.nodes[2].state == NodeState::None && !r.output.contains("b\n"));
  r = run("echo a\nfalse\necho $?\n", d, 0, false); // goes on, and $? is as in the script
  CHECK(!r.success && r.order == "0 1 2 " && r.output == "a\n1\n" && r.nodes[2].state == NodeState::Done);
  r = run("false\nA=1\necho $?\n", d, 0, false);
  CHECK(r.output == "0\n");
  r = run("set -e\nfalse && true\necho $?\n", d, 0, false); // does not end a script with set -e
  CHECK(r.order == "0 1 2 ");
  r = run("echo a\nexit 7\necho b\n", d);
  CHECK(!r.success && r.nodes[1].exit_code == 7 && r.output == "a\n");
  r = run("set -e\nls /no/such/file\necho b\n", d, 0, false);
  CHECK(!r.success && r.nodes[1].state == NodeState::Failed && !r.output.contains("b\n"));

  /* a question is seen before the answer; in a terminal, except on Windows */
  bool sent = false;
  r = run("read -p 'go on? ' x\necho \"got $x\"\nif [ -t 1 ]; then echo terminal; fi\n", d, 0, true, [&](Runner &q, const QString &o) {
    if (!sent && o.contains("go on? ")) {
      sent = true;
      q.sendInput("yes\n");
    }
  });
  CHECK(sent && r.success && r.output.contains("got yes\n"));
#ifdef Q_OS_WIN
  for (const char *words : {"-r -p '%1' x", "-rp '%1' x", "-p'%1' x", "x -p '%1'"}) { // the question once, and only if a person is asked
    const QString question = QString("read ") + QString(words).arg("go on?");
    r = run(question + " <<< a\necho \"<$x>\"\n" + question + " < /dev/null\n", d, 0, false);
    CHECK(!r.output.contains("go on?"));
  }
#else
  CHECK(r.output.endsWith("terminal\n"));
#endif

  /* what the script does with its own output does not disturb the reports */
  r = run("exec > log.txt\necho hidden\necho more\n", d);
  CHECK(r.success && r.order == "0 1 2 " && r.output.isEmpty());
  r = run("printf '10%%\\r20%%\\n\\033[1mbold\\033[0m\\303\\251\\n'\n", d);
  CHECK(r.output == QString::fromUtf8("10%\r20%\nbold\u00e9\n"));
  r = run("seq 1 20000\necho end\n", d);
  CHECK(r.success && r.output.count('\n') == 20001 && r.output.endsWith("20000\nend\n"));

  /* a program that is missing is found before anything runs */
  r = run("touch ran\nno_such_program -x\n", d);
  CHECK(!r.started && r.error.contains("no_such_program") && !QFile::exists(d + "/ran"));
  CHECK(!run("echo a\n", d + "/none").started);

  /* a described file that is not written, or left from before */
  QDir(d).mkdir("bin");
  auto program = [&](const char *name, const QByteArray &text) {
    QFile f(d + "/bin/" + name);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(text);
    f.close();
    CHECK(makeProgram(f.fileName()));
  };
  beforePath(d + "/bin");
  program("mbgrid", "#!/bin/sh\necho grid\n");
  r = run("mbgrid -Og\necho after\n", d);
  CHECK(!r.success && r.nodes[0].state == NodeState::Failed && r.nodes[0].message == "did not write g.grd" && r.order == "0 ");
  CHECK(run("mbgrid -Og\necho after\n", d, 0, false).order == "0 1 "); // unless the person wants to go on
  program("mbgrid", "#!/bin/sh\n: > g.grd\n");
  CHECK(run("mbgrid -Og\n", d).nodes[0].message == "wrote nothing into g.grd");
  /* programs that print an error and return 0 */
  for (const char *text : {"Unable to open data list file: no.mb-1\\n\\nProgram terminated in function <mb_make_info_datalist>",
                           "Unrecognized mbset command: NO:1", "Input Data Type:     Unknown?", "Bins set using data:             0",
                           "mbgrid: unrecognized option --foo"}) {
    program("mbgrid", QString("#!/bin/sh\necho x > g.grd\nprintf '%1'\n").arg(text).toUtf8());
    r = run("mbgrid -Og\necho after\n", d);
    CHECK(!r.success && r.order == "0 " && r.nodes[0].state == NodeState::Failed && r.nodes[0].exit_code == 0 &&
          r.nodes[0].message.startsWith("reported a problem: "));
    r = run("mbgrid -Og\necho after\n", d, 0, false);
    CHECK(!r.success && r.order == "0 1 " && r.nodes[1].state == NodeState::Done);
  }
  CHECK(r.nodes[0].message.contains("--foo"));
  program("mbgrid", "#!/bin/sh\necho x > g.grd\necho 'mbgrid: unrecognized option --foo'\necho 'Program <mbgrid> Terminated'\nexit 9\n");
  r = run("mbgrid -Og\necho after\n", d);
  CHECK(r.nodes[0].exit_code == 9 && r.nodes[0].message == "ended with error 9: mbgrid: unrecognized option --foo");
  r = run("echo 'Program <x> Terminated'\necho after\n", d); // not an MB-System command: only a hint
  CHECK(r.success && r.nodes[0].state == NodeState::Warning && r.nodes[1].state == NodeState::Done);
  program("mbgrid", "#!/bin/sh\necho x > g.grd\necho 'Bins set using data:             10'\necho 'usage of memory: 3'\n");
  CHECK(run("mbgrid -Og\n", d).nodes[0].state == NodeState::Done);
  r = run("read x <<< 5\nfalse || echo $x\necho \"<$?>\"\nread y\necho \"$y\"\n", d, 0, true, [](Runner &q, const QString &o) {
    if (o.endsWith("<0>\n"))
      q.sendInput("typed\n");
  });
  CHECK(r.success && r.output.contains("typed"));
  QFile::remove(d + "/g.grd");
  program("mbgrid", "#!/bin/sh\necho grid\n");
  {
    QFile g(d + "/g.grd");
    CHECK(g.open(QIODevice::ReadWrite));
    g.write("x");
    g.flush();
    CHECK(g.setFileTime(QDateTime::currentDateTime().addSecs(-3600), QFileDevice::FileModificationTime));
  }
  CHECK(run("mbgrid -Og\n", d).nodes[0].message.contains("older"));
  program("mbgrid", "#!/bin/sh\necho x > ../g.grd\n");
  CHECK(run("cd sub\nmbgrid -Og\n", d).nodes[1].state == NodeState::Failed);
  program("mbgrid", "#!/bin/sh\necho x > g.grd\n");
  CHECK(run("cd sub\nmbgrid -Og\n", d).nodes[1].state == NodeState::Done); // looked for where the script is

  /* mbprocess without parameter files does nothing and does not say so */
  program("mbprocess", "#!/bin/sh\n");
  QDir(d).mkdir("sw");
  run("touch sw/a.mb59\n", d);
  program("mbm_makedatalist", "#!/bin/sh\necho a > datalist.mb-1\n");
  r = run("cd sw\nrm -f ap.mb59\nmbm_makedatalist -S.mb59\nmbprocess\ntouch ap.mb59\nmbprocess\n", d);
  CHECK(r.nodes[3].state == NodeState::Warning && r.nodes[3].message.contains("*p.mb59") && r.nodes[5].state == NodeState::Done);

  /* stop ends the programs too, also one that does not listen */
  QElapsedTimer clock;
  clock.start();
  r = run("echo start\nbash -c 'echo pid $$; sleep 60'\necho never\n", d, 0, true, [](Runner &q, const QString &o) {
    if (o.contains("pid "))
      q.stop();
  });
  CHECK(r.stopped && !r.success && clock.elapsed() < 5000 && r.nodes[1].state == NodeState::Stopped && !r.output.contains("never"));
  for (const char *ignored : {"TERM", "TERM HUP"}) {
    clock.start();
    r = run(QString("bash -c 'trap \"\" %1; echo pid $$; while :; do sleep 0.2; done'\n").arg(ignored), d, 0, true,
            [](Runner &q, const QString &o) {
              if (o.contains("pid "))
                q.stop();
            });
    CHECK(r.stopped && clock.elapsed() < 8000);
    const int pid = r.output.section("pid ", 1).section('\n', 0, 0).toInt();
    CHECK(pid > 0 && QProcess::execute(findBash(QString()), {"-c", QString("kill -0 %1 2> /dev/null").arg(pid)}) != 0);
  }

  printf("%d failures\n", failures);
  return failures != 0;
}
