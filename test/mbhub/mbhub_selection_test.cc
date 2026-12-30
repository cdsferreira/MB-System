/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_selection_test.cc  26/12/2026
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
/* Runs on the files of a survey that are switched on: the changed script, the names of the results,
 * and what is left out; then real runs with small stand-ins for the MB-System programs. */
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include "hub_history.h"
#include "hub_map.h"
#include "hub_results.h"
#include "hub_selection.h"
#include "hub_tree.h"
#include "hub_widget.h"
#include "mbhub_stand_ins.h"
#include "hub_window.h"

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
  QDir().mkpath(QFileInfo(path).path());
  QFile f(path);
  CHECK(f.open(QIODevice::WriteOnly) && f.write(text) == text.size());
  f.close();
  if (program)
    CHECK(makeProgram(path));
}
static QString get(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString("(not there)");
}

static void makeSurvey(const QString &d) {
  for (const char *f : {"one/a.mb59", "one/b.mb59", "two/c d.mb59", "other/z.mb59"})
    put(d + '/' + f, "x");
  put(d + "/one/datalist.mb-1", "a.mb59 59\nb.mb59 59\n");
  put(d + "/datalist.mb-1", "one/datalist.mb-1 -1\ntwo/c d.mb59 59\n");
  put(d + "/raw.mb-1", "one/a.all 58\none/b.all 58\n");
  put(d + "/one/a.all", "x");
  put(d + "/one/b.all", "x");
  put(d + "/other.mb-1", "other/z.mb59 59\n");
}

static void scripts(const QString &d) {
  Catalog cat;
  CHECK(cat.load());
  makeSurvey(d);
  const SurveyItem survey = readSurvey(d + "/datalist.mb-1");
  const QSet<QString> off = {d + "/one/b.mb59"};
  Selection last;
  /* the text of the steps that run, one per line; settings are left out */
  auto changed = [&](const QString &text) {
    const Workflow w = Workflow::fromText(text, cat);
    last = selectFiles(w, stepRange(0, int(w.nodes().size()) - 1), survey, off, d);
    if (!last.ok())
      return "error: " + last.error;
    const Workflow now = Workflow::fromText(last.text, cat);
    QStringList l;
    for (int i : last.steps)
      l << now.script().statements[now.nodes()[i].statement].text;
    return l.join('\n');
  };
  const QString in = "mbhub_runs/selection/datalist.mb-1", processed = "mbhub_runs/selection/datalistp.mb-1";

  SAME(changed("mbprocess"), "mbprocess --input=" + in);
  CHECK(last.datalists.size() >= 1 && last.datalists[0].first == in && last.datalists[0].second.contains("../../one/a.mb59 59") &&
        last.datalists[0].second.contains("../../two/c d.mb59 59") && !last.datalists[0].second.contains("b.mb59"));
  SAME(changed("mbprocess -I datalist.mb-1 -C4 # all\n"), "mbprocess -I " + in + " -C4");
  SAME(changed("mbprocess -I one/datalist.mb-1"), "mbprocess -I mbhub_runs/selection/one_datalist.mb-1");
  SAME(changed("mbinfo -I one/a.mb59"), "mbinfo -I one/a.mb59"); // a file
  SAME(changed("mbinfo -I raw.mb-1"), "mbinfo -I mbhub_runs/selection/raw.mb-1"); // the raw files of the same survey
  bool raw = false;
  for (const auto &l : last.datalists)
    raw = raw || (l.first.endsWith("raw.mb-1") && l.second.contains("a.all") && !l.second.contains("b.all"));
  CHECK(raw);
  SAME(changed("mbgrid -I other.mb-1 -O ref"), "mbgrid -I other.mb-1 -O ref"); // another survey
  CHECK(last.notes.join(' ').contains("other.mb-1 as it is"));

  /* the processed files: by the name, also if the list is not made yet */
  SAME(changed("mbdatalist -Z\nmbgrid -I datalistp.mb-1 -O map -A2"), "mbgrid -I " + processed + " -O map_selection -A2");
  CHECK(last.datalists.last().second.startsWith("$PROCESSED\n") || last.datalists[1].second.startsWith("$PROCESSED\n"));
  SAME(changed("mbgrid -I datalist.mb-1"), "mbgrid --output=grid_selection -I " + in); // the default name

  /* the steps that make the lists would put all files in again */
  changed("mbdatalist -Z\nmbprocess");
  CHECK(last.notes.join(' ').contains("Step 1, mbdatalist, is left out: the Hub makes the list itself"));
  SAME(changed("mbm_makedatalist -S.all -P -Oraw.mb-1\nmbpreprocess --input=raw.mb-1\nmbm_makedatalist -S.mb59 -P\nmbdatalist --input=datalist.mb-1 --make-ancilliary --datalistp\n"
               "mbdatalist -VNZ\nmbdatalist -Iraw.mb-1 > datalist.mb-1\nls *.mb59 > datalist.mb-1\ncp raw.mb-1 datalist.mb-1\nmbprocess\nmbgrid -Idatalistp.mb-1 -Omap"),
       "mbpreprocess --input=raw.mb-1\nmbdatalist --input=" + in + " --make-ancilliary\nmbdatalist --input=" + in + " -VN\nmbprocess --input=" + in +
           "\nmbgrid -I" + processed + " -Omap_selection");
  CHECK(last.notes.size() == 6 && last.notes[1].contains("Step 2, mbpreprocess, uses all files") && last.notes[2].contains("Step 3, mbm_makedatalist, is left out"));

  /* names follow through plots, settings, pipes to files, folders and GMT */
  SAME(changed("N=map\nmbgrid -Idatalistp.mb-1 -O$N -M\nmbm_grdplot -I$N.grd -Oplot -MNIdatalistp.mb-1 -L\"$N of map\"\nbash plot.cmd\ngmt psconvert plot.ps -Tj\nps2pdf plot.ps\n"
               "gmt grdmath map_sd.grd 2 MUL = twice.grd\ngmt grdinfo twice.grd > info.txt\ncp info.txt last.txt\nmbinfo -I map.mb-1"),
       "mbgrid -I" + processed + " -Omap_selection -M\nmbm_grdplot -Imap_selection.grd -Oplot_selection -MNI" + processed +
           " -L\"$N of map\"\nbash plot_selection.cmd\ngmt psconvert plot_selection.ps -Tj\nps2pdf plot_selection.ps\n"
           "gmt grdmath map_selection_sd.grd 2 MUL = twice_selection.grd\ngmt grdinfo twice_selection.grd > info_selection.txt\ncp info_selection.txt last_selection.txt\nmbinfo -I map_selection.mb-1");
  SAME(changed("mbgrid -Idatalistp.mb-1 -Oout/map\nmbm_grdplot -I out/map.grd\nbash out/map.grd.cmd"),
       "mbgrid -I" + processed + " -Oout/map_selection\nmbm_grdplot -I out/map_selection.grd\nbash out/map_selection.grd.cmd");
  SAME(changed("mblist -I datalist.mb-1 > track.txt"), "mblist -I " + in + " > track_selection.txt");
  /* a base that is drawn first belongs to the same plot */
  SAME(changed("mbgrid -Idatalistp.mb-1 -Omap\ngmt basemap -R0/1/0/1 -JM6i -B1 > fig.ps\ngmt grdimage map.grd >> fig.ps"),
       "mbgrid -I" + processed + " -Omap_selection\ngmt basemap -R0/1/0/1 -JM6i -B1 > fig_selection.ps\ngmt grdimage map_selection.grd >> fig_selection.ps");
  /* other names that only look alike */
  SAME(changed("mbgrid -Idatalistp.mb-1 -Omap\nmbm_grdplot -I mymap.grd -O mapped\nmbm_grdplot -I a/map.grd -O third"),
       "mbgrid -I" + processed + " -Omap_selection\nmbm_grdplot -I mymap.grd -O mapped\nmbm_grdplot -I a/map.grd -O third");

  /* averages use all files, and so do the corrections that are set */
  SAME(changed("mbgrid -Idatalistp.mb-1 -Otopo\nmbbackangle -I datalist.mb-1 -T topo.grd\nmbset -PAMPCORRFILE:datalist.mb-1_tot.aga\nmbset -PAMPSSCORRTOPOFILE:topo.grd"),
       "mbgrid -I" + processed + " -Otopo_selection\nmbbackangle -I datalist.mb-1 -T topo.grd\nmbset --input=" + in + " -PAMPCORRFILE:datalist.mb-1_tot.aga\nmbset --input=" + in +
           " -PAMPSSCORRTOPOFILE:topo.grd");
  CHECK(last.notes.size() == 1 && last.notes[0].contains("uses all files"));

  /* up to date for all files: only the grid is made; a step that runs takes those after it with it */
  {
    const Workflow w = Workflow::fromText("mbmakeplatform --swath=datalist.mb-1 --output=p.plf\nmbclean -Idatalist.mb-1\nmbprocess -Idatalist.mb-1\n"
                                          "mbbackangle -I datalist.mb-1\nmbgrid -Idatalistp.mb-1 -Omap", cat);
    CHECK(selectFiles(w, {0, 1, 2, 3, 4}, survey, off, d).steps == QVector<int>({0, 1, 2, 3, 4}));
    const Selection s = selectFiles(w, {0, 1, 2, 3, 4}, survey, off, d, {0, 1, 2, 3, 4});
    CHECK(s.steps == QVector<int>({4}) && s.notes.size() == 4);
    SAME(s.notes.value(0), "Step 1, mbmakeplatform, is left out: its result for the whole survey is up to date.");
    SAME(s.notes.value(1), "Step 2, mbclean, is left out: its files are up to date.");
    CHECK(selectFiles(w, {0, 1, 2, 3, 4}, survey, off, d, {0, 2, 3, 4}).steps == QVector<int>({1, 2, 3, 4}));
    CHECK(!selectFiles(w, {0, 1}, survey, off, d, {0, 1}).ok());
    /* mbpreprocess interpolates over all files, those after it take the ones that are on */
    SAME(changed("mbpreprocess --input=datalist.mb-1\nmbclean -Idatalist.mb-1"), "mbpreprocess --input=datalist.mb-1\nmbclean -I" + in);
    CHECK(last.notes.size() == 1 && last.notes[0].endsWith("uses all files: what it writes for one depends on the others."));
  }

  /* left out: what cannot be told */
  for (const char *step : {"for f in map.grd; do cp $f x.grd; done", "python draw.py map.grd", "rm datalist.mb-1", "gmt grdcut map.grd -G$(date).grd"}) {
    SAME(changed(QString("mbgrid -Idatalistp.mb-1 -Omap\n") + step), "mbgrid -I" + processed + " -Omap_selection");
    CHECK(last.notes.size() == 1 && last.notes[0].contains("left out"));
  }
  SAME(changed("echo hello\nfor i in 1 2; do echo $i; done"), "echo hello\nfor i in 1 2; do echo $i; done");

  CHECK(changed("cd sub\nmbprocess").startsWith("error: Step 1 goes to another folder"));
  CHECK(changed("mbprocess -I later.mb-1").contains("later.mb-1 is not there yet"));
  CHECK(changed("mbprocess -I $(ls *.mb-1)").startsWith("error") || changed("mbprocess -I $(ls *.mb-1)").contains("$(ls"));
  const Workflow w = Workflow::fromText("mbprocess -I one/datalist.mb-1", cat);
  CHECK(selectFiles(w, {0}, survey, {d + "/one/a.mb59", d + "/one/b.mb59"}, d).error.contains("no file of one/datalist.mb-1 is on"));

  SAME(selectionName("a/map.grd"), "a/map_selection.grd");
  SAME(selectionName("grid_0.5m"), "grid_0.5m_selection");
  SAME(selectionName("map"), "map_selection");
  put(d + "/r/map_selection.grd.ps", "x");
  CHECK(selectionResults(d + "/r/map.grd.ps") == QStringList(d + "/r/map_selection.grd.ps") && selectionResults(d + "/r/other.ps").isEmpty());
}

/* the stand-ins write which files they were given */
static void runs(const QString &d) {
  makeSurvey(d);
  const QString bin = d + "/bin/";
  const QByteArray read = "#!/bin/bash\nin=datalist.mb-1; out=grid\nfor a in \"$@\"; do case \"$a\" in */edit.mb-1) in=$a;; --input=*) in=${a#*=};; -I*) in=${a#-I};; -O*) out=${a#-O};; esac; done\n"
                          "files() { while read -r l; do case \"$l\" in '$'*) ;; *-1) (cd \"$(dirname \"$1\")\"; files \"${l% -1}\");; *) l=${l%% 59*}; echo -n \"$(basename \"$l\") \";; esac; done < \"$1\"; }\n";
  put(bin + "mbprocess", read + "files \"$in\" >> processed.txt; echo >> processed.txt\n", true);
  put(bin + "mbgrid", read + "files \"$in\" > $out.grd\n", true);
  put(bin + "mbbackangle", read + "files \"$in\" > angles.txt; echo t > $in\"_tot.aga\"; echo t > $in\"_tot.sga\"\n", true);
  put(bin + "mbdatalist", read + "for f in $(files \"${2:-$in}\"); do case $f in d.*) ;; *) echo $f;; esac; done\n", true); // reads all
  put(bin + "mbeditviz-qt", read + "files \"$in\" > opened.txt; [ -e noedit ] || echo e > one/a.mb59.esf\n", true);
  put(bin + "gmt", "#!/bin/sh\nexit 1\n", true);
  beforePath(bin);
  put(d + "/datalistp.mb-1", "$PROCESSED\ndatalist.mb-1 -1\n");
  put(d + "/slow.sh", "#!/bin/bash\ntrue\nsleep 1.4\ntrue\n");
  put(d + "/s.sh", "#!/bin/bash\n#zone# All\nmbprocess\nmbgrid -Idatalistp.mb-1 -Omap\nmbbackangle -Idatalist.mb-1\n");

  HubWindow w;
  w.show();
  HubWidget *h = w.hub();
  h->setKeepsRecords(true);
  auto wait = [&] {
    QElapsedTimer all, quiet;
    all.start();
    quiet.start();
    while (quiet.elapsed() < 350 && all.elapsed() < 20000) {
      QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
      if (h->isRunning() || h->survey()->isBusy() || h->map()->isBusy())
        quiet.restart();
    }
  };
  /* answers the next menu or question with the entry that starts so */
  auto answer = [&](const QString &start) {
    auto *t = new QTimer(&w);
    QObject::connect(t, &QTimer::timeout, t, [t, start] {
      if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
        for (QAction *a : menu->actions())
          if (a->text().startsWith(start)) {
            menu->setActiveAction(a);
            t->deleteLater();
            QKeyEvent e(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(menu, &e);
            return;
          }
      }
      else if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
        for (QAbstractButton *b : box->buttons())
          if (b->text() == start) {
            t->deleteLater();
            b->click();
            return;
          }
    });
    t->start(20);
  };
  w.open(d + "/s.sh");
  wait();
  const QString text = h->workflow().text();
  h->runZone(0, false); // all are on: no question
  wait();
  SAME(get(d + "/map.grd"), "a.mb59 b.mb59 c d.mb59 ");
  SAME(get(d + "/processed.txt"), "a.mb59 b.mb59 c d.mb59 \n");
  CHECK(h->result(0).state == NodeState::Done && h->result(1).state == NodeState::Done);

  h->survey()->switchFiles({d + "/one/b.mb59"}, false);
  CHECK(h->onlyOn()); // who switches a file off wants a run without it
  h->runZone(0, false);
  wait();
  SAME(get(d + "/map.grd"), "a.mb59 b.mb59 c d.mb59 "); // as it was
  SAME(get(d + "/map_selection.grd"), "a.mb59 c d.mb59 ");
  SAME(get(d + "/processed.txt"), "a.mb59 b.mb59 c d.mb59 \na.mb59 c d.mb59 \n");
  SAME(get(d + "/angles.txt"), "a.mb59 b.mb59 c d.mb59 ");
  CHECK(h->workflow().text() == text);
  CHECK(h->notice().startsWith("Finished for 2 of 3 files."));
  CHECK(h->result(0).state == NodeState::Done && h->result(1).state == NodeState::Done); // for all files
  SAME(h->map()->gridShown(), d + "/map_selection.grd");
  int selections = 0;
  for (const ResultFile &f : resultsOf(h->workflow(), d))
    selections += f.selection && f.paths == QStringList(d + "/map_selection.grd");
  CHECK(selections == 1);

  /* Run leaves out what is up to date for all files, so that this stays so */
  QFile::remove(d + "/map_selection.grd");
  h->runNow();
  wait();
  SAME(get(d + "/map_selection.grd"), "a.mb59 c d.mb59 ");
  SAME(get(d + "/processed.txt"), "a.mb59 b.mb59 c d.mb59 \na.mb59 c d.mb59 \n"); // not again
  for (int i = 0; i < 3; i++)
    CHECK(h->result(i).state == NodeState::Done);

  h->setOnlyOn(false);
  h->runSelected(); // none is selected
  h->runAll();
  wait();
  SAME(get(d + "/map_selection.grd"), "a.mb59 c d.mb59 ");
  CHECK(get(d + "/processed.txt").endsWith("a.mb59 b.mb59 c d.mb59 \n") && !h->notice().contains("2 of 3"));

  /* the choice of the files and the grid come back with the script; nothing of it asks to be saved */
  {
    QString error;
    CHECK(h->saveScript(d + "/s.sh", &error));
    h->map()->showGrid(d + "/map_selection.grd");
    h->setOnlyOn(true);
    CHECK(!h->isModified());
    w.open(d + "/slow.sh");
    wait();
    CHECK(!h->onlyOn());
    w.open(d + "/s.sh");
    wait();
    CHECK(h->onlyOn());
    CHECK(!h->isModified());
    SAME(h->map()->gridShown(), d + "/map_selection.grd");
    h->setOnlyOn(false); // by hand, with a file off
    h->map()->showGrid(d + "/map.grd");
    h->survey()->switchFiles({d + "/one/a.mb59"}, false);
    CHECK(h->onlyOn());
    h->setOnlyOn(false);
    h->survey()->switchFiles({d + "/one/a.mb59"}, true); // one more on is no wish for a part
    CHECK(!h->onlyOn());
    w.open(d + "/s.sh");
    wait();
    CHECK(!h->onlyOn());
    SAME(h->map()->gridShown(), d + "/map.grd");
  }

  /* results of a part of the files are out of date if a file in them, or their grid, is newer */
  {
    const QString p = d + "/part";
    put(p + "/x.mb59", "x");
    put(p + "/xp.mb59", "x");
    put(p + "/map_selection.mb-1", "P:x.mb59 59 1.000000\n");
    put(p + "/map_selection.grd", "g");
    put(p + "/plot_selection.ps", "p");
    put(p + "/map.grd", "g");
    const Workflow part = Workflow::fromText("mbgrid -Ix.mb-1 -Omap\nmbm_grdplot -Imap.grd -Oplot\nbash plot.cmd\n", *h->workflow().catalog());
    auto age = [&](const QString &name, int seconds) {
      QFile f(p + '/' + name);
      CHECK(f.open(QIODevice::ReadWrite) && f.setFileTime(QDateTime::currentDateTime().addSecs(-seconds), QFileDevice::FileModificationTime));
    };
    auto old = [&] {
      QStringList names;
      for (const ResultFile &f : resultsOf(part, p))
        if (f.old)
          names << QFileInfo(f.paths.first()).fileName();
      names.sort();
      return names.join(' ');
    };
    age("xp.mb59", 30);
    age("map_selection.grd", 20);
    age("plot_selection.ps", 10);
    SAME(old(), "");
    age("plot_selection.ps", 25);
    SAME(old(), "plot_selection.ps");
    age("plot_selection.ps", 10);
    age("xp.mb59", 5);
    SAME(old(), "map_selection.grd plot_selection.ps");
  }

  /* edit two, one gets edits: that one is processed, and the grid that the map shows is made */
  QFile::remove(d + "/map.grd");
  QFile::remove(d + "/map_selection.grd");
  put(d + "/map_selection.grd", "old");
  h->checkFiles();
  h->map()->showGrid(d + "/map_selection.grd");
  answer("Process and Grid");
  h->editFiles({d + "/one/a.mb59", d + "/two/c d.mb59"});
  wait();
  wait();
  SAME(get(d + "/opened.txt"), "a.mb59 c d.mb59 ");
  CHECK(get(d + "/processed.txt").endsWith("c d.mb59 \na.mb59 \n"));
  SAME(get(d + "/map_selection.grd"), "a.mb59 c d.mb59 ");
  CHECK(!QFile::exists(d + "/map.grd") && h->workflow().text() == text && h->workflow().nodes().size() == 3);
  CHECK(h->notice().contains("Finished for the edited file"));
  CHECK(get(h->lastRecord()).contains("----- Step added, Process swath data") && get(h->lastRecord()).contains("----- Step 2, Grid"));

  /* "without asking": the next time there is no question, as long as this script is open */
  auto edit = [&](const QString &file) { // until the run that follows has ended
    bool ended = false;
    const auto c = QObject::connect(h->runner(), &Runner::finished, &w, [&ended] { ended = true; });
    QElapsedTimer t;
    t.start();
    h->editFiles({file});
    while (!ended && t.elapsed() < 10000)
      QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
    QObject::disconnect(c);
    CHECK(ended);
    wait();
  };
  auto *tick = new QTimer(&w);
  QObject::connect(tick, &QTimer::timeout, tick, [tick] {
    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
      tick->deleteLater();
      box->checkBox()->setChecked(true);
      for (QAbstractButton *b : box->buttons())
        if (b->text().remove('&') == "Process and Grid")
          return b->click();
    }
  });
  tick->start(20);
  CHECK(h->afterEdit() == HubWidget::AfterEdit::Ask);
  edit(d + "/one/a.mb59");
  CHECK(h->afterEdit() == HubWidget::AfterEdit::ProcessAndGrid);
  put(d + "/map_selection.grd", "old");
  QFile::remove(d + "/processed.txt");
  edit(d + "/one/a.mb59");
  SAME(get(d + "/processed.txt"), "a.mb59 \n");
  SAME(get(d + "/map_selection.grd"), "a.mb59 c d.mb59 ");
  /* with the grid of all files nothing is left to do for the first two steps */
  h->setOnlyOn(false);
  h->runAll();
  wait();
  CHECK(h->result(0).state == NodeState::Done && h->result(1).state == NodeState::Done && h->result(2).state == NodeState::Done);
  h->map()->showGrid(d + "/map.grd");
  QThread::msleep(200); // more than the tolerance of the times
  edit(d + "/one/a.mb59");
  CHECK(h->result(0).state == NodeState::Done && h->result(1).state == NodeState::Done);
  /* but not if there is something else to process */
  QThread::msleep(200);
  put(d + "/one/b.mb59.esf", "e");
  QThread::msleep(200);
  edit(d + "/one/a.mb59");
  CHECK(h->result(0).state == NodeState::Outdated && h->result(1).state == NodeState::Outdated);
  QFile::remove(d + "/one/b.mb59.esf");
  h->map()->showGrid(d + "/map_selection.grd");
  h->setOnlyOn(true);

  /* the other editors; mbvelocitytool-qt takes one file, and mbset gives its profile to the others */
  {
    put(bin + "mbedit-qt", read + "files \"$in\" > opened.txt; echo e > one/a.mb59.esf\n", true);
    put(bin + "mbnavedit-qt", read + "files \"$in\" > opened.txt; echo n > one/a.mb59.nve\n", true);
    put(bin + "mbvelocitytool-qt", "#!/bin/bash\necho \"$*\" > opened.txt; echo p > \"$4.svp\"; printf 'SVPMODE 1\\nANGLEMODE 1\\nSOUNDSPEEDREF 1\\n' > \"$4.par\"\n", true);
    put(bin + "mbset", read + "files \"$2\" > set.txt; shift 2; echo \"$*\" >> set.txt\n", true);
    const QStringList two = {d + "/one/a.mb59", d + "/two/c d.mb59"};
    auto close = [&](const char *editor) { // until it is closed and the questions are answered
      bool ended = false;
      const auto c = QObject::connect(h, &HubWidget::editorClosed, h, [&ended] { ended = true; });
      h->editFiles(two, editor);
      QElapsedTimer t;
      t.start();
      while (!ended && t.elapsed() < 10000)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
      QObject::disconnect(c);
      CHECK(ended);
      wait();
    };
    for (const char *editor : {"mbedit-qt", "mbnavedit-qt"}) {
      QThread::msleep(200);
      QFile::remove(d + "/processed.txt");
      close(editor);
      SAME(get(d + "/opened.txt"), "a.mb59 c d.mb59 ");
      SAME(get(d + "/processed.txt"), "a.mb59 \n");
    }
    for (const bool all : {true, false}) {
      QThread::msleep(200);
      QFile::remove(d + "/processed.txt");
      answer(all ? "Use for All" : "Only a.mb59");
      close("mbvelocitytool-qt");
      SAME(get(d + "/opened.txt"), "-F 59 -I " + d + "/one/a.mb59\n");
      SAME(get(d + "/processed.txt"), all ? "a.mb59 c d.mb59 \n" : "a.mb59 \n");
      SAME(get(d + "/set.txt"), all ? "a.mb59 c d.mb59 -PSVPMODE:1 -PANGLEMODE:1 -PSOUNDSPEEDREF:1 -PSVPFILE:" + d + "/one/a.mb59.svp\n" : "(not there)");
      QFile::remove(d + "/set.txt");
    }
    h->editFiles({d + "/one/a.mb59"}, "mbnothing-qt");
    SAME(h->notice(), "mbnothing-qt was not found on this computer.");
    for (const char *f : {"/one/a.mb59.nve", "/one/a.mb59.svp", "/one/a.mb59.par"})
      QFile::remove(d + f);
  }
  /* all four are in the menu */
  {
    QStringList entries;
    auto *t = new QTimer(&w);
    QObject::connect(t, &QTimer::timeout, t, [t, &entries] {
      if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
        for (const QAction *a : menu->actions())
          if (a->text().startsWith("Edit in "))
            entries << a->text().mid(8);
        t->deleteLater();
        menu->close();
      }
    });
    t->start(20);
    h->survey()->selectFiles({d + "/one/a.mb59"});
    h->survey()->showMenuFor(w.geometry().center());
    SAME(entries.join(' '), "mbeditviz-qt mbedit-qt mbnavedit-qt mbvelocitytool-qt");
  }

  /* the plots of the grid are made with it, other steps that read it are not run */
  put(bin + "mbm_grdplot", "#!/bin/bash\nfor a in \"$@\"; do case \"$a\" in -I*) in=${a#-I};; -O*) out=${a#-O};; esac; done\necho \"cat $in > $out.ps\" > $out.cmd\n", true);
  put(bin + "mbm_grdinfo", "#!/bin/bash\necho x >> info.txt\n", true);
  put(d + "/plots.sh", "#!/bin/bash\nmbprocess\nmbgrid -Idatalistp.mb-1 -Omap\nmbm_grdinfo -Imap.grd\nmbm_grdplot -Imap.grd -Oplot\nbash plot.cmd\n");
  w.open(d + "/plots.sh");
  wait();
  for (const bool part : {false, true}) {
    h->survey()->switchFiles({d + "/one/b.mb59"}, !part);
    h->setOnlyOn(part);
    h->runAll();
    wait();
    const QString end = part ? "_selection" : "";
    QFile::remove(d + "/plot" + end + ".ps");
    QFile::remove(d + "/info.txt");
    h->map()->showGrid(d + "/map" + end + ".grd");
    CHECK(h->processFiles({d + "/one/a.mb59"}, true));
    wait();
    SAME(get(d + "/plot" + end + ".ps"), get(d + "/map" + end + ".grd"));
    SAME(get(d + "/map" + end + ".grd"), part ? "a.mb59 c d.mb59 " : "a.mb59 b.mb59 c d.mb59 ");
    CHECK(!QFile::exists(d + "/info.txt"));
  }
  w.open(d + "/s.sh");
  wait();
  h->map()->showGrid(d + "/map_selection.grd");
  h->setOnlyOn(true);

  /* the bottom line of the window during a run */
  {
    auto *line = w.findChild<QLabel *>("progress");
    CHECK(line && line->isHidden() && h->runProgress().isEmpty());
    w.open(d + "/slow.sh");
    wait();
    CHECK(h->afterEdit() == HubWidget::AfterEdit::Ask);
    QStringList seen;
    h->runAll();
    CHECK(h->isRunning() && line->isVisible() && line->text() == "Running... 0 steps of 3 done. Time elapsed: 00:00:00");
    while (h->isRunning()) {
      QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
      if (line->isVisible() && !seen.contains(line->text()))
        seen << line->text();
    }
    wait();
    CHECK(seen.contains("Running... 1 step of 3 done. Time elapsed: 00:00:00") && seen.contains("Running... 1 step of 3 done. Time elapsed: 00:00:01"));
    CHECK(line->isHidden());
    w.open(d + "/s.sh");
    wait();
    h->map()->showGrid(d + "/map_selection.grd");
    h->setOnlyOn(true);
  }

  /* edits that come during a run wait for its end */
  h->setAfterEdit(HubWidget::AfterEdit::ProcessAndGrid);
  QFile::remove(d + "/processed.txt");
  h->runZone(0, false);
  CHECK(h->isRunning());
  emit h->editorClosed({d + "/two/c d.mb59"});
  wait();
  wait();
  CHECK(get(d + "/processed.txt").endsWith("\nc d.mb59 \n"));
  /* another window asks again */
  {
    HubWindow other;
    CHECK(other.hub()->afterEdit() == HubWidget::AfterEdit::Ask);
  }
  h->setAfterEdit(HubWidget::AfterEdit::Ask);

  /* a script that lists the raw files first: the panel goes on to the datalist made after it */
  {
    const QString n = QFileInfo(d).path() + "/new";
    QDir().mkpath(n);
    put(n + "/a.all", "x");
    h->newScript("#!/bin/bash\nls\n", n);
    wait();
    CHECK(h->survey()->datalist().isEmpty());
    put(n + "/datalist_raw.mb-1", "a.all 58\n");
    h->checkFiles();
    wait();
    CHECK(h->survey()->datalist().endsWith("/datalist_raw.mb-1"));
    QFile::remove(d + "/opened.txt");
    h->editFiles({n + "/a.all"}); // the editor cannot read it
    CHECK(h->notice().contains("a.all is a raw file") && h->notice().contains("have to be preprocessed"));
    put(n + "/a.mb59", "x");
    h->checkFiles();
    wait();
    h->editFiles({n + "/a.all"});
    CHECK(h->notice().contains("Edit the preprocessed files instead"));
    put(n + "/datalist.mb-1", "a.mb59 59\n");
    h->checkFiles();
    wait();
    CHECK(h->survey()->datalist().endsWith("/datalist.mb-1") && h->survey()->survey().items.value(0).name == "a.mb59");
    /* one that a person has chosen stays */
    CHECK(h->survey()->setDatalist(n + "/datalist_raw.mb-1"));
    h->checkFiles();
    wait();
    CHECK(h->survey()->datalist().endsWith("/datalist_raw.mb-1"));
    w.open(d + "/s.sh");
    wait();
  }

  /* closed without edits: no question */
  put(d + "/noedit", "");
  QFile::remove(d + "/opened.txt");
  h->editFiles({d + "/one/b.mb59"});
  wait();
  SAME(get(d + "/opened.txt"), "b.mb59 ");
  CHECK(!QApplication::activeModalWidget());

  /* a version that leaves out paths with a blank: they are reached through a link */
  put(bin + "mbdatalist", "#!/bin/bash\nlist() { while read -r f rest; do if [ \"$rest\" = -1 ]; then (cd \"$(dirname \"$1\")\"; list \"$f\"); elif [ -f \"$(dirname \"$1\")/$f\" ]; then echo \"$f\"; fi; done < \"$1\"; }\nlist \"$2\"\n", true);
  put(bin + "mbeditviz-qt", "#!/bin/bash\ncat \"$2\" > opened.txt; read -r f rest < \"$2\"; f=mbhub_runs/selection/$f; [ -f \"$f\" ] && echo e > \"$f.esf\"\n", true);
  QDir().mkpath(d + "/two/day 2");
  put(d + "/two/day 2/e.mb59", "x");
  put(d + "/datalist.mb-1", "one/datalist.mb-1 -1\ntwo/c d.mb59 59\ntwo/day 2/e.mb59 59\n");
  h->survey()->refresh();
  wait();
  answer("Process Only");
  h->editFiles({d + "/two/day 2/e.mb59"});
  wait();
  wait();
  CHECK(QFile::exists(d + "/two/day 2/e.mb59.esf") && !get(d + "/opened.txt").contains("day 2") && get(d + "/opened.txt").contains("e.mb59 59"));
  CHECK(get(d + "/processed.txt").endsWith("\ne.mb59 \n"));
  CHECK(!get(d + "/mbhub_runs/selection/edited.mb-1").contains("day 2"));
  QFile::remove(d + "/opened.txt");
  h->editFiles({d + "/two/c d.mb59"}); // the blank is in the name of the file
  wait();
  CHECK(h->notice().contains("blank in their name") && !QFile::exists(d + "/opened.txt"));

  /* runs on all files with such a version: the lists are read through links, all else is as in the script */
  const QByteArray cuts = "#!/bin/bash\nin=datalist.mb-1; out=grid\nfor a in \"$@\"; do case \"$a\" in --input=*) in=${a#*=};; -I*) in=${a#-I};; -O*) out=${a#-O};; esac; done\n"
                          "files() { while read -r f rest; do if [ \"$rest\" = -1 ]; then (cd \"$(dirname \"$1\")\"; files \"$f\"); elif [ -f \"$(dirname \"$1\")/$f\" ]; then echo -n \"$(basename \"$f\") \"; fi; done < \"$1\"; }\n";
  put(bin + "mbprocess", cuts + "files \"$in\" > processed.txt; echo $in > list.txt\n", true);
  put(bin + "mbgrid", cuts + "files \"$in\" > $out.grd; [ ! -e fail ]\n", true);
  put(bin + "mbbackangle", cuts + "files \"$in\" > angles.txt; echo t > $in\"_tot.aga\"; echo t > $in\"_tot.sga\"\n", true);
  h->survey()->switchFiles({d + "/one/b.mb59"}, true);
  QFile::remove(d + "/map.grd");
  put(d + "/datalist.mb-1", "one/datalist.mb-1 -1\n");
  put(d + "/new.txt", "one/a.mb59 59\ntwo/day 2/e.mb59 59\n");
  put(bin + "mbm_grdplot", "#!/bin/bash\necho \"$@\" > plot.txt; echo x > plot.cmd\n", true);
  put(d + "/blank.sh", "#!/bin/bash\ncp new.txt datalist.mb-1\nmbprocess\nmbgrid -Idatalist.mb-1 -Omap\nmbbackangle -Idatalist.mb-1\nmbgrid -Idatalist.mb-1 -Otwo | cat\ncp datalist.mb-1 copy.mb-1\nmbm_grdplot -Imap.grd -Oplot -MNIdatalist.mb-1\n");
  w.open(d + "/blank.sh");
  wait();
  const QString script = h->workflow().text();
  h->run(stepRange(0, 6));
  wait();
  SAME(get(d + "/processed.txt"), "a.mb59 e.mb59 "); // the list as step 1 made it
  SAME(get(d + "/list.txt"), "mbhub_runs/all_files/datalist.mb-1\n");
  SAME(get(d + "/map.grd"), "a.mb59 e.mb59 ");
  SAME(get(d + "/angles.txt"), "a.mb59 "); // its results have the name of the datalist
  SAME(get(d + "/copy.mb-1"), get(d + "/new.txt"));
  CHECK(get(d + "/plot.txt").contains("-MNImbhub_runs/all_files/datalist.mb-1"));
  CHECK(QFile::exists(d + "/datalist.mb-1_tot.aga") && h->workflow().text() == script);
  CHECK(h->result(1).state == NodeState::Done && h->result(2).state == NodeState::Done);
  CHECK(h->result(3).state == NodeState::Warning && h->result(3).message.startsWith("left out 1 of 2 files (e.mb59)"));
  CHECK(h->notice().startsWith("Finished, but step 4 left out 1 of 2 files (e.mb59)"));

  /* the grid of before a run is kept, but not by a step that failed */
  const QString kept = earlierGrid(d + "/map.grd", d), now = get(d + "/map.grd");
  put(d + "/map.grd", "first");
  h->run({2});
  wait();
  CHECK(get(d + "/map.grd") == now && get(kept) == "first" && !QFile::exists(kept + ".new"));
  put(d + "/fail", "");
  h->run({2});
  wait();
  CHECK(h->result(2).state == NodeState::Failed && get(kept) == "first" && !QFile::exists(kept + ".new"));
  QFile::remove(d + "/fail");
  h->run({2});
  wait();
  CHECK(get(kept) == now);

  /* the grid gets another name in the script: the earlier one stays in the lists, after those of the script */
  {
    const QString name = d + "/map.grd", next = d + "/again.grd";
    auto listed = [&](const QString &file) {
      History history;
      history.open(d);
      const QVector<ResultFile> all = resultsOf(h->workflow(), d, history.results());
      QStringList found;
      bool earlier = false;
      for (const ResultFile &f : all) {
        CHECK(f.node < 0 || !earlier); // these are last
        earlier = earlier || f.node < 0;
        if (f.paths.contains(file))
          found << (f.node < 0 ? f.note() + ": " + f.made : QString::number(f.node));
      }
      return found.join(", ");
    };
    h->map()->showGrid(name);
    SAME(listed(name), "2"); // once, as the result of its step
    QString text = h->workflow().text();
    const QString old = text;
    put(d + "/renamed.sh", text.replace("-Omap\n", "-Oagain\n").replace("-Imap.grd", "-Iagain.grd").toUtf8());
    w.open(d + "/renamed.sh");
    wait();
    h->map()->showGrid(name);
    SAME(listed(name), "earlier run: mbgrid -Idatalist.mb-1 -Omap");
    h->run({2});
    wait();
    SAME(listed(next), "2");
    SAME(listed(name), "earlier run: mbgrid -Idatalist.mb-1 -Omap");
    SAME(h->map()->gridShown(), next); // the new one takes the place of the earlier one
    h->map()->showGrid(name); // and this one is still to be had
    SAME(h->map()->gridShown(), name);
    h->checkFiles(); // nothing is new
    SAME(h->map()->gridShown(), name);
    h->run({2}); // made again under the same name
    wait();
    SAME(h->map()->gridShown(), next);
    /* a saved difference; and a file that is gone is not listed */
    put(d + "/minus.grd", "x");
    QString error;
    History history;
    history.open(d);
    CHECK(history.addDifference(d + "/minus.grd", "again.grd minus map.grd", &error));
    SAME(listed(d + "/minus.grd"), "difference: again.grd minus map.grd");
    QFile::remove(d + "/minus.grd");
    SAME(listed(d + "/minus.grd"), "");
    w.open(d + "/blank.sh");
    wait();
    SAME(h->workflow().text(), old);
    SAME(listed(name), "2");
    SAME(listed(next), "earlier run: mbgrid -Idatalist.mb-1 -Oagain");
    QFile::remove(next);
  }

  /* a blank in the name of the file; and an error in such a step ends the run */
  put(d + "/new.txt", "one/a.mb59 59\ntwo/c d.mb59 59\ntwo/day 2/e.mb59 59\n");
  h->run({0, 1, 2});
  wait();
  SAME(get(d + "/processed.txt"), "a.mb59 e.mb59 ");
  CHECK(h->result(1).state == NodeState::Warning && h->notice().contains("left out 1 of 3 files (c d.mb59)"));
  put(d + "/fail", "x");
  QFile::remove(d + "/angles.txt");
  h->run({1, 2, 3});
  wait();
  CHECK(h->result(2).state == NodeState::Failed && !QFile::exists(d + "/angles.txt"));
  QFile::remove(d + "/fail");

  /* a version that reads them: the script as it is */
  put(bin + "mbdatalist", read + "for f in $(files \"${2:-$in}\"); do case $f in d.*) ;; *) echo $f;; esac; done\n#\n", true);
  h->run({1});
  wait();
  SAME(get(d + "/list.txt"), "datalist.mb-1\n");
  put(d + "/datalist.mb-1", "one/datalist.mb-1 -1\ntwo/c d.mb59 59\ntwo/day 2/e.mb59 59\n");
  w.open(d + "/s.sh");
  wait();

  /* closing the Hub leaves the editor open */
  put(bin + "mbeditviz-qt", "#!/bin/sh\nsleep 1\necho done > closed.txt\n", true);
  {
    HubWindow second;
    second.show();
    second.open(d + "/s.sh");
    QElapsedTimer read;
    read.start();
    while (read.elapsed() < 300 || second.hub()->survey()->isBusy())
      QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
    second.hub()->editFiles({d + "/one/b.mb59"});
    SAME(second.hub()->notice(), "");
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 300)
      QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
  }
  QElapsedTimer t;
  t.start();
  while (!QFile::exists(d + "/closed.txt") && t.elapsed() < 5000)
    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
  CHECK(QFile::exists(d + "/closed.txt"));
}

int main(int argc, char **argv) {
  QApplication app(argc, argv);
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
  QTemporaryDir own_settings;
  if (qEnvironmentVariableIsEmpty("MBHUB_SETTINGS")) // not those of the person who runs it
    qputenv("MBHUB_SETTINGS", (own_settings.path() + "/settings.ini").toLocal8Bit());
  QTemporaryDir dir;
  const QString d = QFileInfo(dir.path()).canonicalFilePath();
  scripts(d + "/scripts");
  QTimer::singleShot(0, [&] {
    runs(d + "/runs");
    app.quit();
  });
  app.exec();
  printf("%d failures\n", failures);
  return failures != 0;
}
