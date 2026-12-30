/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_results_test.cc  26/12/2026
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
/* What is kept of the runs of a folder: records, which steps are out of date, lock files,
 * previews of the files, and the copy of a script for another survey. Small stand-ins take the
 * place of the MB-System programs and of GMT. */
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QElapsedTimer>
#include <QPushButton>
#include <QToolButton>
#include <QSlider>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>

#include "hub_canvas.h"
#include "hub_history.h"
#include "hub_results.h"
#include "hub_survey.h"
#include "hub_tree.h"
#include "hub_widget.h"
#include "mbhub_stand_ins.h"

using namespace hub;

#ifdef Q_OS_WIN
static const int kSeconds = 300; // starting a program takes much longer there
#else
static const int kSeconds = 60;
#endif
static int failures = 0;
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)
#define SAME(a, b)                                                                                                               \
  do {                                                                                                                           \
    const QString x_ = (a), y_ = (b);                                                                                            \
    if (x_ != y_) {                                                                                                              \
      printf("line %d: \"%s\"\n  instead of \"%s\"\n", __LINE__, qPrintable(x_), qPrintable(y_));                                \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

static void put(const QString &path, const QByteArray &text, bool program = false) {
  QFile f(path);
  CHECK(f.open(QIODevice::WriteOnly));
  f.write(text);
  f.close();
  if (program)
    CHECK(makeProgram(path));
}
static QString get(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString("(not there)");
}
static void pause(int ms = 150) { QThread::msleep(ms); } // longer than the tolerance for the times of files
static void end(HubWidget &h) {
  QEventLoop loop;
  QObject::connect(h.runner(), &Runner::finished, &loop, &QEventLoop::quit);
  if (h.isRunning())
    loop.exec();
  pause();
}
/* "+" up to date, "o" out of date, "." not run, "!" failed, "-" off */
static QString states(HubWidget &h) {
  h.checkFiles();
  QString s;
  for (int i = 0; i < h.workflow().nodes().size(); i++)
    switch (h.result(i).state) {
    case NodeState::Done:
    case NodeState::Warning: s += '+'; break;
    case NodeState::Outdated: s += 'o'; break;
    case NodeState::None: s += h.workflow().nodes()[i].off ? '-' : '.'; break;
    default: s += '!';
    }
  return s;
}
static QToolButton *runButton(HubWidget &h) {
  for (QToolButton *b : h.findChildren<QToolButton *>())
    if (b->accessibleName() == "Run")
      return b;
  return nullptr;
}

static const char *kScript = "#!/bin/bash\n"
                             "CELL=50\n"
                             "mbm_makedatalist -S.mb59 -Odatalist.mb-1 -V\n"
                             "mbdatalist -I datalist.mb-1 -Z\n"
                             "mbprocess -I datalist.mb-1\n"
                             "mbgrid -I datalistp.mb-1 -E $CELL/$CELL/meters! -O map\n"
                             "mbm_grdplot -I map.grd -O plot\n"
                             "echo unrelated\n";

static void survey(const QString &d) {
  put(d + "/a.mb59", "a");
  put(d + "/b.mb59", "b");
}

/* which steps are out of date, after which change */
static void outOfDate(const QString &d) {
  survey(d);
  put(d + "/s.sh", kScript);
  QString error;
  HubWidget h;
  h.resize(1000, 700);
  h.show();
  h.setKeepsRecords(true);
  CHECK(h.openScript(d + "/s.sh", &error));
  SAME(states(h), "......");
  CHECK(runButton(h)->text() == "Run"); // all six
  CHECK(h.run(0, 5));
  end(h);
  SAME(states(h), "++++++");
  runButton(h)->click();
  CHECK(!h.isRunning() && h.notice().startsWith("All results are up to date.") && runButton(h)->text() == "Run");

  /* another Hub, later */
  {
    HubWidget later;
    later.setKeepsRecords(true);
    CHECK(later.openScript(d + "/s.sh", &error));
    SAME(states(later), "++++++");
    CHECK(later.result(0).message.startsWith("ran on "));
  }

  /* a setting: the steps with it, and what comes after them; they get a clock */
  auto amber = [&h] {
    const QImage image = h.canvas()->image(1);
    int n = 0;
    for (int y = 0; y < image.height(); y++)
      for (int x = 0; x < image.width(); x++)
        n += image.pixelColor(x, y) == QColor(245, 150, 0);
    return n;
  };
  h.canvas()->selectNode(-1);
  CHECK(amber() == 0);
  h.editSetting(0, "100");
  SAME(states(h), "+++oo+");
  h.canvas()->selectNode(-1);
  CHECK(amber() > 1000);
  /* the light around a selected step */
  const QImage dark = h.canvas()->image(1);
  h.canvas()->selectNode(0);
  const QImage lit = h.canvas()->image(1);
  const QPoint beside(30 + 40 - 6, 30 + 40 + 30); // left of the first step
  CHECK(dark.size() == lit.size() && dark.pixelColor(beside) != lit.pixelColor(beside) && lit.pixelColor(beside).blue() > lit.pixelColor(beside).red() + 40);
  CHECK(h.result(4).message == "out of date: step 4 was changed or has not run");
  CHECK(!h.result(3).follows && h.result(4).follows && runButton(h)->text() == "Run 2 Changed" && runButton(h)->toolTip().contains("It started here:\nStep 4,"));
  { // also after the script was saved and opened again
    CHECK(h.saveScript(d + "/s2.sh", &error));
    HubWidget later;
    later.setKeepsRecords(true);
    CHECK(later.openScript(d + "/s2.sh", &error));
    SAME(states(later), "+++oo+");
    CHECK(!later.result(3).follows && later.result(4).follows);
    CHECK(h.openScript(d + "/s.sh", &error));
    h.editSetting(0, "100");
  }
  h.editSetting(0, "50");
  SAME(states(h), "++++++"); // that is what ran
  h.editSetting(0, "100");
  h.runChangedSteps();
  end(h);
  SAME(states(h), "++++++");

  /* back to a value that ran before: the file of the other one is there now */
  h.editSetting(0, "50");
  SAME(states(h), "+++oo+");
  h.runChangedSteps();
  end(h);
  SAME(states(h), "++++++");

  /* saved edits of one file */
  put(d + "/b.mb59.esf", "edits");
  SAME(states(h), "++ooo+");
  CHECK(h.result(2).message == "out of date: b.mb59.esf is newer" && !h.result(2).follows && h.result(3).follows && h.result(4).follows);
  CHECK(h.result(4).message.endsWith("; it started at step 3"));
  h.runChangedSteps();
  end(h);
  SAME(states(h), "++++++");

  /* a new file of the survey */
  put(d + "/c.mb59", "c");
  SAME(states(h), "ooooo+");
  CHECK(h.result(0).message.contains("c.mb59 is not in datalist.mb-1"));
  h.runChangedSteps();
  end(h);
  SAME(states(h), "++++++");

  /* one step again: those after it */
  CHECK(h.run(2, 2));
  end(h);
  SAME(states(h), "+++oo+");
  CHECK(h.run(3, 4));
  end(h);
  SAME(states(h), "++++++");

  /* a result is gone */
  CHECK(QFile::remove(d + "/map.grd"));
  SAME(states(h), "+++oo+");
  h.runChangedSteps();
  end(h);
  SAME(states(h), "++++++");

  /* a step that fails is run again, and so is what comes after it */
  put(d + "/fail", "");
  CHECK(h.run(3, 5));
  end(h);
  SAME(states(h).left(5), "+++!o");
  CHECK(QFile::remove(d + "/fail"));
  h.runChangedSteps();
  end(h);
  SAME(states(h), "++++++");

  /* a step that is switched off is not judged and not run */
  h.canvas()->selectNode(3);
  h.switchSelected();
  CHECK(states(h)[3] == '-');
  h.switchSelected();
  SAME(states(h), "++++++");

  /* a text file cannot be read as the state: everything has to run, nothing breaks */
  put(recordFolder(d) + "/steps.json", "{\"steps\":[{\"command\":3},7,");
  HubWidget broken;
  broken.setKeepsRecords(true);
  CHECK(broken.openScript(d + "/s.sh", &error));
  SAME(states(broken), "......");
}

/* the same command twice, files that a step writes into, windows, unknown programs */
static void harder(const QString &d) {
  survey(d);
  put(d + "/p.txt", "x");
  put(d + "/s.sh", "echo a > o.txt\ncat p.txt o.txt > q.txt\necho a > o.txt\ntouch o.txt\nmbeditviz-qt -I a.mb59\n");
  QString error;
  HubWidget h;
  h.setKeepsRecords(true);
  CHECK(h.openScript(d + "/s.sh", &error));
  CHECK(h.run(0, 4));
  end(h);
  SAME(states(h), "+++++"); // o.txt is newer than step 2, but later steps wrote it
  put(d + "/p.txt", "y");
  SAME(states(h), "+o+++");
  put(d + "/a.mb59", "newer");
  CHECK(states(h)[4] == '+'); // a window is not opened again by itself
}

/* mbotps writes the .par files that it reads: an editor that adds to them does not make the tides out of date */
static void ownFiles(const QString &d) {
  survey(d);
  put(d + "/datalist.mb-1", "a.mb59 59\nb.mb59 59\n");
  put(d + "/s.sh", "mbotps -I datalist.mb-1 -M\nmbprocess -I datalist.mb-1\n");
  QString error;
  HubWidget h;
  h.setKeepsRecords(true);
  CHECK(h.openScript(d + "/s.sh", &error) && h.run(0, 1));
  end(h);
  SAME(states(h), "++");
  put(d + "/a.mb59.par", "edited");
  SAME(states(h), "+o");
  put(d + "/a.mb59", "newer");
  SAME(states(h), "oo");
}

static void records(const QString &d) {
  survey(d);
  put(d + "/my run.sh", "N=7\necho one $N\nprintf '1%%\\r50%%\\r100%%\\n'\nfalse\necho never\n");
  QString error;
  {
    HubWidget h;
    CHECK(h.openScript(d + "/my run.sh", &error) && h.run(0, 0));
    end(h);
    CHECK(!QFileInfo::exists(recordFolder(d)) && h.lastRecord().isEmpty()); // only if it is asked for
    h.setKeepsRecords(true);
    CHECK(h.run(0, 3));
    end(h);
    const QString r = get(h.lastRecord());
    CHECK(QFileInfo(h.lastRecord()).fileName().endsWith("_my run.txt"));
    for (const char *part : {"MB-System 9.9 (", "Steps:     all 4", "N = 7", "\none 7\n", "\n100%\n", "Step 1 done", "Step 3 failed", "Ended with an error", "echo never\n", "===== Summary"})
      if (!r.contains(part)) {
        printf("the record has no \"%s\":\n%s\n", part, qPrintable(r));
        failures++;
      }
    CHECK(!r.contains("50%\r") && !r.contains("Step 4 "));
  }
  /* closed in the middle of a run */
  auto *h = new HubWidget;
  h->setKeepsRecords(true);
  put(d + "/long.sh", "sleep 5\n");
  CHECK(h->openScript(d + "/long.sh", &error) && h->run(0, 0));
  const QString path = h->lastRecord();
  delete h;
  CHECK(get(path).contains("The Hub was closed during the run."));
  /* a folder that cannot be written: the script runs all the same */
  if (QFile::remove(d + "/x"), QDir(d).mkdir("x")) {
    put(d + "/x/s.sh", "echo hello\n");
    HubWidget w;
    w.setKeepsRecords(true);
    CHECK(w.openScript(d + "/x/s.sh", &error));
    QFile::setPermissions(d + "/x", QFile::ReadOwner | QFile::ExeOwner);
    const bool root = QFile(d + "/x/try").open(QIODevice::WriteOnly); // root may write anywhere
    CHECK(w.run(0, 0));
    end(w);
    CHECK(w.result(0).state == NodeState::Done && (root || w.lastRecord().isEmpty()));
    QFile::setPermissions(d + "/x", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  }
}

static void locks(const QString &d) {
  QDir(d).mkdir("in");
  const QByteArray lock = "File a locked at 1.0\nLocking Program: mbnotrunning\nLocking User: me\nLocking CPU: here\nLocking Time: Sat Dec 26\nLocking Purpose ID: 1\n";
  put(d + "/a.mb59.lck", lock);
  put(d + "/in/b.mb59.lck", QByteArray(lock).replace("mbnotrunning", "mbhub_results_test"));
  put(d + "/other.lck", "of another program");
  put(d + "/s.sh", "echo a\n");
  /* a file of the survey, deeper, with a lock that tells nothing: MB-System takes it as locked */
  QDir(d).mkpath("leg/day 2");
  put(d + "/leg/day 2/c.mb59", "data");
  put(d + "/leg/day 2/c.mb59.lck", "x\n");
  put(d + "/datalist.mb-1", "leg/day 2/c.mb59 59 1\n");
  const QVector<LockFile> l = findLocks(d);
  const QVector<LockFile> three = findLocks(d, {d + "/leg/day 2/c.mb59", d + "/a.mb59", d + "/not_there.mb59"});
  CHECK(three.size() == 3 && three[0].program.isEmpty() && !three[0].running && describe(three[0]).contains("c.mb59.lck: does not tell"));
  CHECK(l.size() == 2 && l[0].program == "mbnotrunning" && !l[0].running && l[1].running && l[0].user == "me" && l[0].computer == "here");
  QString error;
  HubWidget h;
  h.show();
  h.survey()->show(); // read while in view
  CHECK(h.openScript(d + "/s.sh", &error));
  QPushButton *b = nullptr; // they are looked for in a thread
  QElapsedTimer patience;
  patience.start();
  while (!b && patience.elapsed() < 5000) {
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    for (QPushButton *x : h.findChildren<QPushButton *>())
      if (x->text().startsWith("Remove 3 Locks"))
        b = x;
  }
  CHECK(b && b->isVisible());
  auto answer = [](const QString &text) {
    QTimer::singleShot(200, [text] {
      auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      CHECK(box);
      for (QAbstractButton *x : box ? box->buttons() : QList<QAbstractButton *>())
        if (x->text().remove('&').startsWith(text))
          return x->click();
      if (box)
        box->reject();
    });
  };
  answer("Cancel");
  h.removeLocks();
  CHECK(QFile::exists(d + "/a.mb59.lck"));
  answer("Remove");
  h.removeLocks();
  CHECK(!QFile::exists(d + "/a.mb59.lck") && !QFile::exists(d + "/in/b.mb59.lck") && QFile::exists(d + "/other.lck") && !QFile::exists(d + "/leg/day 2/c.mb59.lck"));
  CHECK(h.notice() == "3 lock files were removed." && b && !b->isVisible());
}

static void thumbnails(const QString &d) {
  survey(d);
  put(d + "/s.sh", QByteArray(kScript) + "bash plot.cmd\ngmt psconvert plot.ps -Tj\nmbm_grdtiff -I map.grd -O map\nbash map.cmd\n");
  put(d + "/map.grd", "grid");
  put(d + "/plot.ps", "%!PS\n");
  QImage image(300, 100, QImage::Format_RGB32);
  image.fill(Qt::blue);
  CHECK(image.save(d + "/plot.png") && image.save(d + "/plot.ppm") && image.save(d + "/left_over.png"));
  QString error;
  HubWidget h;
  h.resize(1000, 800);
  h.show();
  CHECK(h.openScript(d + "/s.sh", &error));
  auto *tabs = h.findChild<QTabWidget *>();
  auto *list = h.results()->findChild<QListWidget *>();
  auto look = [&] {
    h.checkFiles();
    QEventLoop loop;
    QTimer t;
    QObject::connect(&t, &QTimer::timeout, [&] {
      if (!h.results()->isBusy())
        loop.quit();
    });
    t.start(20);
    loop.exec();
  };
  look();
  CHECK(list->count() == 0); // nothing is drawn as long as the tab is not in view
  tabs->setCurrentWidget(h.results());
  look();
  /* one for the grid, one for the plot in its formats; none for a picture that no step names */
  CHECK(list->count() == 2);
  if (list->count() != 2)
    return;
  CHECK(list->item(0)->text() == "map.grd\nstep 4" && list->item(1)->text() == "plot\nstep 7");
  CHECK(list->item(0)->toolTip().contains("z: -5000 to -1000") && list->item(0)->toolTip().contains("100 x 50 cells"));
  CHECK(list->item(1)->toolTip().contains("plot.png") && list->item(1)->toolTip().contains("plot.ps") && list->item(1)->toolTip().contains("300 x 100 pixels"));
  const Thumbnail t = makeThumbnail({d + "/map.grd"}, d, false);
  CHECK(t.image.size() == QSize(4, 2) && qAbs(t.aspect - 2) < 0.01);
  /* a click shows the step, a step its thumbnail */
  emit list->itemClicked(list->item(1));
  CHECK(h.canvas()->selectedNode() == 6 && list->item(1)->isSelected() && !list->item(0)->isSelected());
  h.canvas()->selectNode(3);
  CHECK(list->item(0)->isSelected() && !list->item(1)->isSelected());
  h.canvas()->pointAt(4);
  h.newScript("echo a\n"); // while the light is on
  CHECK(h.openScript(d + "/s.sh", &error));
  tabs->setCurrentWidget(h.results());
  look();
  h.results()->sizeSlider()->setValue(300);
  CHECK(list->iconSize() == QSize(300, 300));
  /* written again while its thumbnail is made: nothing else asks for a new one */
  put(d + "/map.grd", "slow");
  h.checkFiles();
  CHECK(h.results()->isBusy());
  put(d + "/map.grd", "grid again");
  {
    QEventLoop loop;
    QTimer t;
    QObject::connect(&t, &QTimer::timeout, [&] {
      if (!h.results()->isBusy())
        loop.quit();
    });
    t.start(20);
    loop.exec();
  }
  CHECK(list->item(0)->toolTip().contains("-5000 to -1000"));
  /* a grid that GMT cannot read, and one that is gone */
  put(d + "/map.grd", "broken");
  look();
  CHECK(list->item(0)->toolTip().contains("No thumbnail: cannot read"));
  CHECK(QFile::remove(d + "/map.grd"));
  look();
  CHECK(list->count() == 1);
  /* closing while one is drawn */
  put(d + "/map.grd", "slow");
  auto *w = new HubWidget;
  w->show();
  CHECK(w->openScript(d + "/s.sh", &error));
  w->findChild<QTabWidget *>()->setCurrentWidget(w->results());
  CHECK(w->results()->isBusy());
  delete w;
}

/* the viewers that a script starts */
static void viewers(const QString &d) {
  put(d + "/bin/open", "#!/bin/sh\necho \"$@\" >> opened\n", true);
  put(d + "/bin/myview", "#!/bin/sh\necho \"$@\" >> opened\n", true);
  put(d + "/bin/mbdefaults", "#!/bin/sh\n[ $# = 0 ] || echo \"set $@\" >> opened\nprintf 'ps viewer:  myview\\nimg viewer: Default\\nproject:    none\\n'\n", true);
  const QByteArray path = qgetenv("PATH");
  beforePath(d + "/bin");
  put(d + "/a b.ps", "%!PS\n");
  put(d + "/s.sh", "v=$(mbdefaults | grep 'ps viewer:' | cut -d ' ' -f 4); $v 'a b.ps' &\nwait\nopen 'a b.ps'\nopen notes.txt\nmbdefaults --lonflip=0\nmbdefaults\n");
  QString error;
  for (bool hold : {true, false}) {
    QFile::remove(d + "/opened");
    HubWidget h;
    h.setHoldsPlots(hold);
    CHECK(h.openScript(d + "/s.sh", &error));
    QString out;
    QObject::connect(h.runner(), &Runner::output, [&out](const QString &t) { out += t; });
    CHECK(h.run(0, int(h.workflow().nodes().size()) - 1));
    end(h);
    SAME(get(d + "/opened"), hold ? "notes.txt\nset --lonflip=0\n" : "a b.ps\na b.ps\nnotes.txt\nset --lonflip=0\n");
    CHECK(out.count("Not opened: a b.ps") == (hold ? 2 : 0) && out.contains("ps viewer:  myview"));
  }
  qputenv("PATH", path);
}

static void another(const QString &d) {
  const Catalog &cat = *[] {
    static Catalog c;
    CHECK(c.load());
    return &c;
  }();
  const QString from = d + "/old", to = d + "/new", empty = d + "/kmall";
  for (const QString &f : {from, to, empty, d + "/old2"})
    QDir().mkpath(f);
  survey(from);
  survey(to);
  put(empty + "/x.kmall", "x");
  put(from + "/tide.txt", "tide");
  put(from + "/s.sh", QByteArray(kScript) + "mbset -PTIDEFILE:tide.txt -PTIDEFORMAT:1 -PTIDEMODE:1 -I datalist.mb-1\nls " + from.toUtf8() + "/a.mb59 " + d.toUtf8() + "/old2\n");
  const QByteArray before = get(from + "/s.sh").toUtf8();
  const Workflow w = Workflow::fromText(get(from + "/s.sh"), cat);
  const SurveyPlan good = planSurvey(w, from, to), bad = planSurvey(w, from, empty);
  CHECK(good.warnings.isEmpty() && good.names_old_folder);
  if (!good.warnings.isEmpty())
    printf("%s\n", qPrintable(good.warnings.join('\n')));
  CHECK(bad.warnings.size() == 1 && bad.warnings[0].contains("it holds .kmall files"));
  SurveyDialog dialog(w, cat, from, from + "/s.sh");
  { /* without settings: no empty space between the rows, also in a large window */
    const Workflow plain = Workflow::fromText("mbinfo -Idatalist.mb-1\n", cat);
    SurveyDialog small(plain, cat, from, from + "/s.sh");
    small.setFolder(to);
    small.show();
    CHECK(small.height() < 260);
    small.resize(640, 700);
    QCoreApplication::processEvents();
    const auto fields = small.findChildren<QLineEdit *>();
    CHECK(fields.size() == 2 && qAbs(fields[0]->y() - fields[1]->y()) < 60 && qMin(fields[0]->y(), fields[1]->y()) < 90);
  }
  dialog.setFolder(from); // the same folder
  dialog.accept();
  CHECK(dialog.script().isEmpty());
  dialog.setFolder(to);
  dialog.findChild<QTreeWidget *>()->topLevelItem(0)->setText(1, "25");
  dialog.accept();
  SAME(dialog.script(), to + "/s.sh");
  const QString made = get(to + "/s.sh");
  CHECK(made.contains("CELL=25\n") && made.contains("ls " + to + "/a.mb59 " + d + "/old2\n") && QFile::exists(to + "/s.sh.mbhub"));
  CHECK(QFile::exists(to + "/tide.txt") == good.files.contains("tide.txt"));
  SAME(get(from + "/s.sh"), QString::fromUtf8(before));
  /* the drawing comes along */
  HubWidget h, copy;
  QString failed;
  CHECK(h.openScript(from + "/s.sh", &failed) && QDir().mkpath(d + "/third"));
  h.canvas()->selectNode(0);
  SurveyCopy third;
  third.folder = d + "/third";
  third.name = "t.sh";
  CHECK(createSurvey(h.workflow(), h.catalog(), h.folder(), true, third, &failed) && copy.openScript(d + "/third/t.sh", &failed));
  CHECK(copy.workflow().nodes().size() == h.workflow().nodes().size());
  for (int i = 0; i < copy.workflow().nodes().size(); i++) {
    CHECK(copy.workflow().nodes()[i].position == h.workflow().nodes()[i].position);
    CHECK(i == 0 || copy.workflow().nodes()[i].position != copy.workflow().nodes()[i - 1].position);
  }
  /* nothing is replaced */
  SurveyCopy c;
  c.folder = to;
  c.name = "s.sh";
  QString error;
  CHECK(!createSurvey(w, cat, from, true, c, &error) && error.contains("already has s.sh"));
  SAME(get(to + "/s.sh"), made);
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  if (!canRun()) {
    printf("skipped: no bash\n");
    return 77;
  }
  QTimer watchdog;
  QObject::connect(&watchdog, &QTimer::timeout, [] {
    printf("no end after %d s\n", kSeconds);
    fflush(stdout);
    _Exit(2);
  });
  watchdog.start(kSeconds * 1000);
  QTemporaryDir dir;
  const QString d = QFileInfo(dir.path()).canonicalFilePath();
  QDir(d).mkdir("bin");
  const QString bin = d + "/bin/";
  put(bin + "mbm_makedatalist", "#!/bin/sh\nls *.mb59 | grep -v p.mb59 | sed 's/$/ 59/' > datalist.mb-1\n", true);
  put(bin + "mbdatalist", "#!/bin/sh\n(echo '$PROCESSED'; echo 'datalist.mb-1 -1') > datalistp.mb-1\n", true);
  put(bin + "mbprocess", "#!/bin/sh\nfor f in $(ls *.mb59 | grep -v p.mb59); do cp $f ${f%.mb59}p.mb59; done\n", true);
  put(bin + "mbgrid", "#!/bin/sh\necho \"$@\" > map.grd\necho x > map.grd.cmd\n[ ! -e fail ]\n", true);
  put(bin + "mbm_grdplot", "#!/bin/sh\ncat map.grd > plot.cmd\necho plot > plot.ps\n", true);
  put(bin + "mbotps", "#!/bin/sh\nfor f in a b; do echo t > $f.mb59.tde; echo p > $f.mb59.par; done\n", true);
  put(bin + "mbeditviz-qt", "#!/bin/sh\n", true);
  put(bin + "mbinfo", "#!/bin/sh\necho 'Program mbinfo'\necho 'MB-system Version 9.9'\n", true);
  put(bin + "gmt", "#!/bin/sh\ncase \"$1\" in\n--version) echo 6.5.0;;\ngrdinfo) grep -q broken \"$2\" && { echo 'cannot read'; exit 1; }; grep -q slow \"$2\" && sleep 0.3\n"
                   "echo \"$2: x_min: 10 x_max: 12 x_inc: 0.02 name: longitude n_columns: 100\"\necho \"$2: y_min: 0 y_max: 1 y_inc: 0.02 name: latitude n_rows: 50\"\n"
                   "echo \"$2: v_min: -5000 v_max: -1000 name: z\";;\n"
                   "grdimage) for a in \"$@\"; do case \"$a\" in -A*) printf 'P6 4 2 255\\nabcabcabcabcabcabcabcabc' > \"${a#-A}\";; esac; done;;\nesac\n", true);
  put(bin + "gs", "#!/bin/sh\nexit 1\n", true);
  beforePath(bin);
  QTimer::singleShot(0, [&] {
    for (const char *name : {"date", "hard", "own", "rec", "locks", "view", "open", "open/bin", "survey"})
      QDir(d).mkdir(name);
    outOfDate(d + "/date");
    harder(d + "/hard");
    ownFiles(d + "/own");
    records(d + "/rec");
    locks(d + "/locks");
    thumbnails(d + "/view");
    viewers(d + "/open");
    another(d + "/survey");
    app.quit();
  });
  app.exec();
  printf("%d failures\n", failures);
  return failures != 0;
}
