/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_ui_test.cc  26/12/2026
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
/* The widget inside another window, offscreen: open, select, move, save, open again. */
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include <QActionGroup>
#include <QApplication>
#include <QAbstractButton>
#include <QMessageBox>
#include <QTextBlock>
#include <QScrollBar>
#include <QSet>
#include <QPlainTextEdit>
#include <QAction>
#include <QImage>
#include <QEventLoop>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QMainWindow>
#include <QMouseEvent>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTimer>
#include <QTreeWidget>
#include <QLabel>
#include <QLineEdit>
#include <QTabWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QUndoStack>

#include "hub_canvas.h"
#include "hub_history.h"
#include "hub_map.h"
#include "hub_options.h"
#include "hub_output.h"
#include "hub_results.h"
#include "hub_theme.h"
#include "hub_tree.h"
#include "hub_widget.h"
#include "hub_window.h"
#include "mbhub_stand_ins.h"

static bool can_run = false;
static int failures = 0, reached = 0; // the line of the last check
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    reached = __LINE__;                                                                                                          \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IONBF, 0); // also seen after a crash
  QApplication app(argc, argv);
  QTemporaryDir own_settings;
  if (qEnvironmentVariableIsEmpty("MBHUB_SETTINGS")) // not those of the person who runs it
    qputenv("MBHUB_SETTINGS", (own_settings.path() + "/settings.ini").toLocal8Bit());
  can_run = canRun();
  QTimer watchdog; // started again when the test goes on to its next part
  QObject::connect(&watchdog, &QTimer::timeout, [] {
    printf("no progress for 10 s after line %d\n", reached);
    fflush(stdout);
    _Exit(2);
  });
  watchdog.start(10000);
  QTemporaryDir dir;
  const QString script = dir.filePath("chapter1.cmd");
  CHECK(QFile::copy(argv[1], script));
  QTimer::singleShot(0, [&] {
    QMainWindow host; // stands for the later unified application
    auto *hub = new hub::HubWidget;
    host.setCentralWidget(hub);
    host.resize(1200, 800);
    host.show();
    QString error;
    CHECK(!hub->openScript(dir.filePath("missing"), &error) && !error.isEmpty());
    CHECK(hub->openScript(script, &error));
    CHECK(hub->workflow().nodes().size() == 11);
    CHECK(!hub->isModified());

    /* a script for another shell: said when it is opened, and not run */
    {
      QFile f(dir.filePath("other.csh"));
      CHECK(f.open(QIODevice::WriteOnly) && f.write("#!/bin/csh\nset x = 5\necho $x\n") > 0);
      f.close();
      hub::HubWidget h;
      CHECK(h.openScript(f.fileName(), &error) && h.notice().contains("written for csh"));
      h.runAll();
      CHECK(!h.isRunning() && h.notice().startsWith("Not started. This script is written for csh"));
      CHECK(h.openScript(script, &error) && h.notice().isEmpty());
    }

    /* the running step: a light that changes, and the drawing follows it */
    {
      hub::HubWidget h;
      QString lines = "#!/bin/bash\n";
      for (int k = 0; k < 40; k++)
        lines += QString("mbgrid -I a%1.mb-1 -Oz%1\n").arg(k);
      h.newScript(lines);
      hub::Canvas *c = h.canvas();
      h.resize(1000, 700);
      h.show();
      auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
      };
      auto seen = [c](int n) { // both ends of the node
        return c->viewport()->rect().contains(c->mapFromScene(c->pinPoint(n, -1, false))) &&
               c->viewport()->rect().contains(c->mapFromScene(c->pinPoint(n, -1, true)));
      };
      auto state = [c](int n, hub::NodeState s) {
        hub::NodeResult r;
        r.state = s;
        c->setResult(n, r);
      };
      wait(20);
      c->resetTransform();
      c->centerOn(c->pinPoint(0, -1, false));
      const int items = int(c->scene()->items().size());
      CHECK(c->followsRun() && seen(0) && !seen(39));
      const QPointF before = c->mapToScene(0, 0);
      state(0, hub::NodeState::Running); // in view: nothing moves
      wait(30);
      CHECK(c->mapToScene(0, 0) == before && c->scene()->items().size() == items + 1);
      const QImage a = c->viewport()->grab().toImage();
      wait(700);
      CHECK(c->viewport()->grab().toImage() != a);
      state(0, hub::NodeState::Done);
      CHECK(c->scene()->items().size() == items);
      const QImage still = c->viewport()->grab().toImage();
      wait(150);
      CHECK(c->viewport()->grab().toImage() == still);
      state(39, hub::NodeState::Running);
      wait(700);
      CHECK(seen(39) && !seen(0) && c->transform().m11() == 1);
      state(39, hub::NodeState::Failed);
      c->setFollowsRun(false);
      state(0, hub::NodeState::Running);
      wait(550);
      CHECK(!seen(0));
      c->setFollowsRun(true); // at once
      wait(550);
      CHECK(seen(0));
      state(1, hub::NodeState::Running); // without an end of step 1
      state(39, hub::NodeState::Running);
      h.newScript("echo\n"); // in mid-move
      wait(100);
      CHECK(c->scene()->items().size() <= 2);
    }

    /* the running line is marked and in view, in the script and in the output */
    if (can_run) {
      hub::HubWidget h;
      QString lines = "#!/bin/bash\n";
      for (int k = 0; k < 120; k++)
        lines += "\n";
      h.newScript(lines + "sleep 0.5; echo one\necho two\n");
      h.setFolder(dir.path());
      h.resize(1000, 700);
      h.show();
      auto view = [&h](const char *name) {
        for (QPlainTextEdit *t : h.findChildren<QPlainTextEdit *>())
          if (t->accessibleName() == name)
            return t;
        return static_cast<QPlainTextEdit *>(nullptr);
      };
      QPlainTextEdit *text = view("Script"), *out = view("Output");
      CHECK(text && out && text->isVisible());
      QEventLoop loop;
      int marked = 0;
      QObject::connect(h.runner(), &hub::Runner::nodeStarted, &loop, [&](int n) {
        const auto a = text->extraSelections(), b = out->extraSelections();
        marked += a.size() == 1 && a[0].cursor.blockNumber() == (n == 0 ? 121 : n == 1 ? 121 : 122) && b.size() == 1 &&
                  b[0].cursor.block().text() == QStringList{"sleep 0.5", "echo one", "echo two"}.value(n);
        if (n == 0)
          CHECK(text->isVisible() && text->verticalScrollBar()->value() > 60 && text->viewport()->rect().contains(text->cursorRect(a[0].cursor)));
      });
      QSet<int> alphas; // the marks pulse with the node
      QObject::connect(h.canvas(), &hub::Canvas::pulsed, &loop, [&](qreal) {
        for (QPlainTextEdit *t : {text, out})
          for (const auto &e : t->extraSelections())
            alphas << e.format.background().color().alpha();
      });
      QObject::connect(h.runner(), &hub::Runner::finished, &loop, &QEventLoop::quit);
      h.runAll();
      loop.exec();
      CHECK(marked == h.workflow().nodes().size());
      CHECK(alphas.size() >= 3);
      CHECK(text->extraSelections().isEmpty() && out->extraSelections().isEmpty());
    }

    /* the normal mode: for who has not used the Hub before; it only hides */
    {
      QTemporaryDir dir;
      const QByteArray before = qgetenv("MBHUB_SETTINGS");
      auto settingsFile = [&](const char *name, const QByteArray &text) {
        QFile f(dir.filePath(name));
        CHECK(f.open(QIODevice::WriteOnly) && f.write(text) == text.size());
        qputenv("MBHUB_SETTINGS", QFile::encodeName(f.fileName()));
      };
      auto write = [&](const char *name, const QByteArray &text) {
        QFile f(dir.filePath(name));
        CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(text) == text.size());
      };
      settingsFile("used.ini", "[General]\npanels=x\noptionNames=1\n");
      {
        hub::HubWindow w;
        CHECK(!w.hub()->isSimple() && w.hub()->options()->style() == hub::OptionStyle::Short);
      }
      settingsFile("new.ini", "");
      write("zones.sh", "#!/bin/bash\n#zone# One\necho a\necho b\n#zone# Two\nmbgrid -I x.mb-1 -O y --bogus\n");
      hub::HubWindow w;
      w.show();
      hub::HubWidget *h = w.hub();
      CHECK(h->isSimple() && w.open(dir.filePath("zones.sh")) && !h->isModified());
      auto shown = [&w](const QString &text) {
        for (QAction *a : w.findChildren<QAction *>())
          if (a->text().remove('&') == text && a->isVisible())
            return true;
        return false;
      };
      auto *tabs = h->findChild<QTabWidget *>();
      auto tab = [tabs](const char *name) {
        for (int i = 0; i < tabs->count(); i++)
          if (tabs->tabText(i) == name)
            return tabs->isTabVisible(i);
        return false;
      };
      CHECK(!h->canvas()->isShown(0) && !h->canvas()->isShown(2)); // the zones are folded
      CHECK(!shown("Duplicate Step") && !shown("Save as Template...") && shown("Run") && shown("Advanced Mode") && shown("Undo"));
      CHECK(!tab("Script") && !tab("Output") && tab("Results"));
      CHECK(h->options()->style() == hub::OptionStyle::Long);
      const QString text = h->workflow().text();
      h->runNow(); // an error opens what the programs print; the message names no button that is hidden
      CHECK(!h->isRunning() && h->notice().startsWith("Not started.") && !h->notice().contains("untick"));
      if (can_run) {
        h->run({0});
        QEventLoop loop;
        QObject::connect(h->runner(), &hub::Runner::finished, &loop, &QEventLoop::quit);
        loop.exec();
        CHECK(h->result(0).state == hub::NodeState::Done && !tab("Output"));
        write("bad.sh", "true\nfalse\n");
        CHECK(w.open(dir.filePath("bad.sh")));
        h->runNow();
        loop.exec();
        CHECK(h->result(1).state == hub::NodeState::Failed && tab("Output") && tabs->tabText(tabs->currentIndex()) == "Output");
      }
      { /* with the line ends of Windows */
        write("notepad.sh", "#!/bin/bash\r\nA=5\r\npwd\r\necho $A | cat\r\n");
        CHECK(w.open(dir.filePath("notepad.sh")) && h->notice().contains("line ends of Windows"));
        CHECK(h->workflow().text() == "#!/bin/bash\nA=5\npwd\necho $A | cat\n" && !h->isModified());
        QString error;
        CHECK(h->saveScript(dir.filePath("notepad.sh"), &error));
        QFile saved(dir.filePath("notepad.sh"));
        CHECK(saved.open(QIODevice::ReadOnly) && QString::fromUtf8(saved.readAll()) == h->workflow().text());
        if (can_run) {
          QEventLoop loop;
          QObject::connect(h->runner(), &hub::Runner::finished, &loop, &QEventLoop::quit);
          CHECK(h->run({0, 1}));
          loop.exec();
          CHECK(h->result(1).state == hub::NodeState::Done && h->output()->text().contains("\n5\n"));
        }
      }
      /* a switch in use stays in view */
      h->findChild<QCheckBox *>()->setChecked(false);
      h->canvas()->selectNode(0);
      CHECK(h->findChild<QCheckBox *>()->isVisible());
      CHECK(w.open(dir.filePath("zones.sh")));
      h->setSimple(false);
      CHECK(tab("Script") && shown("Duplicate Step") && h->options()->style() != hub::OptionStyle::Long && h->workflow().text() == text && !h->isModified());
      h->setSimple(true);
      CHECK(!h->isModified());
      h->setSimple(false);
      {
        hub::HubWindow later; // kept
        CHECK(!later.hub()->isSimple());
      }
      before.isNull() ? qunsetenv("MBHUB_SETTINGS") : qputenv("MBHUB_SETTINGS", before);
    }

    /* on top or not, the window stays open */
    {
      hub::HubWindow w;
      w.hub()->setSimple(false);
      w.show();
      for (QAction *a : w.findChildren<QAction *>())
        if (a->text() == "Keep Window on &Top")
          for (int k = 0; k < 2; k++) {
            const bool on = !a->isChecked();
            a->toggle();
            CHECK(w.isVisible() && w.windowFlags().testFlag(Qt::WindowStaysOnTopHint) == on);
          }
    }

    watchdog.start();
    /* the files of the survey */
    {
      QTemporaryDir dir;
      const QString folder = QFileInfo(dir.path()).canonicalFilePath();
      auto put = [&](const QString &name, const QByteArray &text) {
        QDir(folder).mkpath(QFileInfo(name).path());
        QFile f(folder + '/' + name);
        CHECK(f.open(QIODevice::WriteOnly) && f.write(text) == text.size());
      };
      put("try.cmd", "#!/bin/bash\nmbinfo -I datalist.mb-1\n");
      hub::HubWindow w;
      w.hub()->setSimple(false);
      w.show();
      hub::SurveyPanel *p = w.hub()->survey();
      auto wait = [&] { // for the thread that reads
        QElapsedTimer t;
        t.start();
        do
          QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
        while (p->isBusy() && t.elapsed() < 10000);
        CHECK(!p->isBusy());
      };
      QString error;
      w.open(folder + "/try.cmd");
      w.hub()->setFolder(folder);
      wait();
      CHECK(p->isVisible() && p->datalist().isEmpty() && p->tree()->topLevelItemCount() == 0);
      for (const char *f : {"one/a.mb59", "one/b.mb59", "one/sub/c.mb59", "d.mb59"})
        put(f, "x");
      put("one/datalist.mb-1", "a.mb59 59\nb.mb59 59\nsub/c.mb59 59\n");
      put("datalist.mb-1", "one/datalist.mb-1 -1\nd.mb59 59\ngone.mb59 59\n");
      p->refresh(); // finds the new datalist
      wait();
      QTreeWidget *t = p->tree();
      CHECK(t->topLevelItemCount() == 1 && t->topLevelItem(0)->text(0) == "datalist.mb-1");
      auto row = [t](int k) { return t->topLevelItem(0)->child(k); };
      CHECK(t->topLevelItem(0)->childCount() == 3 && row(0)->childCount() == 3 && p->filesOn().size() == 5);
      CHECK(row(2)->text(1).contains("missing") && row(0)->text(1).contains("0 of 3"));
      QTreeWidgetItem *one = row(0);
      one->child(1)->setCheckState(0, Qt::Unchecked); // as a click does
      CHECK(one->checkState(0) == Qt::PartiallyChecked && p->filesOn().size() == 4 && w.hub()->isModified());
      one->setCheckState(0, Qt::Unchecked);
      CHECK(one->child(2)->child(0)->checkState(0) == Qt::Unchecked && p->filesOn().size() == 2);
      one->child(0)->setCheckState(0, Qt::Checked);
      CHECK(one->checkState(0) == Qt::PartiallyChecked && p->filesOn().contains(folder + "/one/a.mb59"));
      row(1)->setSelected(true);
      one->child(0)->setSelected(true);
      CHECK(p->selectedFiles().size() == 2);
      one->child(0)->setCheckState(0, Qt::Unchecked); // both selected ones
      CHECK(p->off().contains(folder + "/d.mb59") && p->off().size() == 4);
      p->switchFiles({folder + "/one/a.mb59", folder + "/d.mb59"}, true);
      CHECK(p->saveDatalist(folder + "/one/some.mb-1", &error));
      QFile some(folder + "/one/some.mb-1");
      CHECK(some.open(QIODevice::ReadOnly) && some.readAll() == "a.mb59 59\n../d.mb59 59\n");
      QFile second(folder + "/one/somep.mb-1");
      CHECK(second.open(QIODevice::ReadOnly) && second.readAll() == "$PROCESSED\nsome.mb-1 -1\n");
      some.close(); // Windows does not replace a file that is open
      second.close();
      CHECK(p->saveDatalist(folder + "/one/some.mb-1", &error)); // the same again
      put("one/xp.mb-1", "of the user\n");
      CHECK(!p->saveDatalist(folder + "/one/x.mb-1", &error) && error.contains("xp.mb-1"));
      t->topLevelItem(0)->setCheckState(0, Qt::Unchecked); // the whole survey
      CHECK(p->filesOn().isEmpty() && row(1)->checkState(0) == Qt::Unchecked);
      t->topLevelItem(0)->setCheckState(0, Qt::Checked);
      CHECK(p->off().isEmpty());
      p->switchFiles({folder + "/one/b.mb59", folder + "/one/sub/c.mb59"}, false);
      /* new states do not change the tree */
      put("one/a.mb59.esf", "x");
      p->refresh();
      wait();
      CHECK(row(0) == one && one->child(0)->text(1).contains("to process") && p->selectedFiles().size() == 2);
      CHECK(w.hub()->saveScript(folder + "/try.cmd", &error));
      w.hub()->newScript();
      wait();
      CHECK(p->off().isEmpty() && p->filesOn().size() == 5);
      w.open(folder + "/try.cmd");
      wait();
      CHECK(p->off().size() == 2 && p->filesOn().size() == 3 && !w.hub()->isModified());
      CHECK(p->setDatalist("one/datalist.mb-1") && !p->setDatalist("none.mb-1"));
      wait();
      CHECK(t->topLevelItem(0)->childCount() == 3 && p->filesOn().size() == 1 && p->state()["datalist"] == "one/datalist.mb-1");
      p->setDatalist("datalist.mb-1"); // another one while it reads
      p->setDatalist("one/datalist.mb-1");
      wait();
      CHECK(t->topLevelItem(0)->childCount() == 3);
      p->refresh(); // and closes while it reads
    }

    watchdog.start();
    /* the map: navigation, the same selection as in the tree, a grid */
    {
      QTemporaryDir dir;
      const QString folder = QFileInfo(dir.path()).canonicalFilePath();
      auto put = [&](const QString &name, const QByteArray &text) {
        QFile f(folder + '/' + name);
        CHECK(f.open(QIODevice::WriteOnly) && f.write(text) == text.size());
      };
      auto line = [](double lon, double lat) {
        return QString("2011 12 19 15 46 27.537000\t1324309587.537000\t%1\t%2\t129.370\t17.604\t5.9950\t 0.410\t-0.620\t 0.0000\t 1 2 3 4\n").arg(lon, 15, 'f', 10).arg(lat, 15, 'f', 10).toUtf8();
      };
      QByteArray nav = "## <yyyy mm dd hh mm ss.ssssss> <epoch seconds> <longitude (deg)>\n", big = nav;
      nav += line(0, 0) + line(10.0, 50.0) + line(10.0, 50.0) + "broken\n" + line(10.1, 50.0);
      put("a.mb59.fnv", nav);
      const QPolygonF a = hub::readNavigation(folder + "/a.mb59.fnv");
      CHECK(a == QPolygonF({QPointF(10, 50), QPointF(10.1, 50)}));
      for (int i = 0; i <= 20000; i++) // read here and there; it crosses 180 degrees
        big += line(i <= 10000 ? 179 + i * 1e-4 : -180 + (i - 10000) * 1e-4, 50.05);
      put("big.fnv", big);
      const QPolygonF b = hub::readNavigation(folder + "/big.fnv");
      CHECK(b.size() > 500 && b.size() < 700 && b.first().x() < 179.01 && qAbs(b.last().x() - 181) < 1e-6);
      for (int i = 1; i < b.size(); i++)
        CHECK(b[i].x() > b[i - 1].x() && b[i].x() - b[i - 1].x() < 0.01);
      CHECK(hub::readNavigation(folder + "/none").isEmpty());

      put("b.mb59.fnv", line(10.0, 50.1) + line(10.1, 50.1));
      put("bp.mb59.fnv", line(10.0, 50.05) + line(10.1, 50.05)); // of the processed file
      CHECK(hub::navigationOf(folder + "/b.mb59") == folder + "/bp.mb59.fnv");
      for (const char *f : {"a.mb59", "b.mb59", "c.mb59"})
        put(f, "x");
      put("datalist.mb-1", "a.mb59 59\nb.mb59 59\nc.mb59 59\n");
      put("try.cmd", "#!/bin/bash\nmbgrid -I datalist.mb-1 -O grid\n");
      hub::HubWindow w;
      w.hub()->setSimple(false);
      w.show();
      hub::MapPanel *m = w.hub()->map();
      hub::MapView *v = m->view();
      hub::SurveyPanel *p = w.hub()->survey();
      auto wait = [&] {
        QElapsedTimer all, quiet;
        all.start();
        quiet.start();
        while (quiet.elapsed() < 350 && all.elapsed() < 20000) { // longer than the map waits for the next move
          QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
          if (p->isBusy() || m->isBusy())
            quiet.restart();
        }
        watchdog.start(); // each map is a step forward; GMT can be slow to start
      };
      w.open(folder + "/try.cmd");
      w.hub()->setFolder(folder);
      wait();
      CHECK(v->isVisible() && v->lines().size() == 3 && v->lines()[2].points.isEmpty() && !v->isEmpty());
      const QPointF on_a = v->toScreen(QPointF(10.05, 50)), on_b = v->toScreen(QPointF(10.05, 50.05));
      CHECK(QRectF(v->rect()).contains(on_a) && on_b.y() < on_a.y() && (v->toMap(on_a) - QPointF(10.05, 50)).manhattanLength() < 1e-9);
      auto mouse = [&](QEvent::Type type, QPointF at, Qt::KeyboardModifiers keys = {}) {
        QMouseEvent e(type, at, v->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, keys);
        QApplication::sendEvent(v, &e);
      };
      auto click = [&](QPointF at, Qt::KeyboardModifiers keys = {}) {
        mouse(QEvent::MouseButtonPress, at, keys);
        mouse(QEvent::MouseButtonRelease, at, keys);
      };
      click(on_b);
      CHECK(v->selected() == QStringList(folder + "/b.mb59") && p->selectedFiles() == v->selected());
      click(on_a, Qt::ShiftModifier);
      CHECK(v->selected().size() == 2 && p->selectedFiles().size() == 2);
      click(on_a, Qt::ControlModifier);
      CHECK(p->selectedFiles() == QStringList(folder + "/b.mb59"));
      click(QPointF(3, 3));
      CHECK(v->selected().isEmpty() && p->selectedFiles().isEmpty());
      p->tree()->topLevelItem(0)->child(0)->setSelected(true); // from the tree
      CHECK(v->selected() == QStringList(folder + "/a.mb59"));
      p->tree()->clearSelection();
      mouse(QEvent::MouseButtonPress, on_b + QPointF(-3, -9), Qt::ShiftModifier); // a frame
      mouse(QEvent::MouseMove, on_b + QPointF(5, 9), Qt::ShiftModifier);
      mouse(QEvent::MouseButtonRelease, on_b + QPointF(5, 9), Qt::ShiftModifier);
      CHECK(v->selected() == QStringList(folder + "/b.mb59"));
      mouse(QEvent::MouseButtonPress, on_a); // moves the map
      mouse(QEvent::MouseMove, on_a + QPointF(30, 20));
      mouse(QEvent::MouseButtonRelease, on_a + QPointF(30, 20));
      CHECK((v->toScreen(QPointF(10.05, 50)) - on_a - QPointF(30, 20)).manhattanLength() < 0.01 && v->selected().size() == 1);
      p->switchFiles({folder + "/a.mb59"}, false);
      CHECK(!v->lines()[0].on && v->lines()[1].on);
      v->fit();
      m->setBackground(folder + "/try.cmd"); // no grid
      wait();
      CHECK(!v->layer(0).error.isEmpty() && v->layer(0).image.isNull());
      if (!QStandardPaths::findExecutable("gmt").isEmpty()) {
        QProcess gmt;
        gmt.setWorkingDirectory(folder);
        gmt.start("gmt", {"grdmath", "-R9.8/10.3/49.9/50.2", "-I0.01", "-fg", "X", "100", "MUL", "Y", "ADD", "=", "grid.grd"});
        CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
        w.hub()->checkFiles(); // the grid of the script comes by itself
        m->setBackground(folder + "/grid.grd");
        wait();
        for (int i : {0, 1}) {
          CHECK(v->layer(i).error.isEmpty() && !v->layer(i).image.isNull());
          CHECK(qAbs(v->layer(i).valueAt(QPointF(10.05, 50.02)) - 1055.02) < 0.01 && std::isnan(v->layer(i).valueAt(QPointF(20, 50))));
        }
        /* all of the grid and the lines */
        m->setBackground({});
        v->fit();
        wait();
        CHECK(QRectF(v->rect()).contains(QRectF(v->toScreen(QPointF(9.8, 50.2)), v->toScreen(QPointF(10.3, 49.9)))));
        /* written again: the map shows the new one */
        gmt.start("gmt", {"grdmath", "grid.grd", "1", "ADD", "=", "new.grd"});
        CHECK(gmt.waitForFinished(20000) && QFile::remove(folder + "/grid.grd") && QFile::rename(folder + "/new.grd", folder + "/grid.grd"));
        w.hub()->checkFiles();
        wait();
        CHECK(qAbs(v->layer(1).valueAt(QPointF(10.05, 50.02)) - 1056.02) < 0.01);
        /* another one, as after a run on a part of the files */
        gmt.start("gmt", {"grdmath", "grid.grd", "5", "ADD", "=", "grid_selection.grd"});
        CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
        w.hub()->checkFiles();
        wait();
        for (double more : {5.0, 0.0}) {
          m->showGrid(folder + (more > 0 ? "/grid_selection.grd" : "/grid.grd"));
          wait();
          CHECK(qAbs(v->layer(1).valueAt(QPointF(10.05, 50.02)) - 1056.02 - more) < 0.01);
        }
        watchdog.start();
        /* backscatter: black is the lowest and white the highest value of the whole grid, evenly or equalized */
        {
          const QString amplitude = folder + "/amplitude.grd";
          gmt.start("gmt", {"grdmath", "-R0/1/0/1", "-I0.01", "-fg", "X", "6", "POW", "90", "MUL", "90", "SUB", "=", amplitude});
          CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
          const std::atomic<bool> go{false};
          auto layer = [&](const QRectF &area, hub::MapColors colors) { return hub::makeLayer(amplitude, area, QSize(300, 300), colors, 0, 0, folder, go); };
          auto grey = [](const hub::MapLayer &l, double x) { // -1: a colour
            const QColor c = l.image.pixelColor(qBound(0, int((x - l.area.left()) / l.area.width() * l.columns), l.columns - 1), l.rows / 2);
            return c.red() == c.green() && c.green() == c.blue() ? c.red() : -1;
          };
          CHECK(grey(layer({}, hub::MapColors::Haxby), 0.5) == -1); // the kind is not known
          gmt.start("gmt", {"grdedit", amplitude, "-D+zAmplitude"});
          CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
          const hub::MapLayer even = layer({}, hub::MapColors::Haxby), equal = layer({}, hub::MapColors::Equalized);
          CHECK(even.backscatter && even.steps.isEmpty() && even.low == -90 && even.high == 0 && equal.steps.size() == 256);
          CHECK(grey(even, 0) == 0 && grey(even, 1) == 255 && grey(even, 0.5) == 4 && qAbs(grey(even, 0.89) - 127) < 3);
          CHECK(grey(equal, 0) == 0 && grey(equal, 1) == 255 && qAbs(grey(equal, 0.5) - 127) < 3 && qAbs(grey(equal, 0.25) - 64) < 3);
          const QRectF part(0.4, 0.4, 0.2, 0.2); // the same greys if only a part is shown
          CHECK(qAbs(grey(layer(part, hub::MapColors::Equalized), 0.5) - 127) < 3 && grey(layer(part, hub::MapColors::Haxby), 0.5) == 4);
          /* the thumbnails have the same greys, also in metres */
          for (const char *metres : {"", "-R500000/501000/5500000/5501000"}) {
            if (*metres) {
              gmt.start("gmt", {"grdedit", amplitude, metres, "-fc", "-D+zAmplitude"});
              CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
            }
            const hub::Thumbnail t = hub::makeThumbnail({amplitude}, folder, go);
            const int half = t.image.width() / 2, y = t.image.height() / 2;
            CHECK(t.image.width() == 101 && qAbs(t.aspect - 1) < 0.01 && t.equalized.size() == t.image.size());
            CHECK(t.image.pixelColor(0, y) == QColor(Qt::black) && t.image.pixelColor(t.image.width() - 1, y) == QColor(Qt::white) && t.image.pixelColor(half, y).red() == 4);
            CHECK(qAbs(t.equalized.pixelColor(half, y).red() - 127) < 3);
          }
          CHECK(hub::makeThumbnail({folder + "/grid.grd"}, folder, go).equalized.isNull());
          /* the choice is there only for such grids */
          QComboBox *greys = nullptr;
          for (QComboBox *b : m->findChildren<QComboBox *>())
            if (b->accessibleName() == "Greys of the grid")
              greys = b;
          CHECK(greys && !greys->isVisible() && !v->layer(1).backscatter);
          for (const char *name : {"+zSidescan", "+zz"}) {
            gmt.start("gmt", {"grdedit", folder + "/grid.grd", "-D" + QString(name)});
            CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
            w.hub()->checkFiles();
            wait();
            CHECK(greys->isVisible() == (name[2] == 'S') && v->layer(1).backscatter == greys->isVisible());
            for (int i : {1, 0}) {
              greys->setCurrentIndex(i);
              emit greys->activated(i);
              wait();
              CHECK(v->layer(1).steps.isEmpty() == (i == 0 || name[2] != 'S'));
            }
          }
        }
        watchdog.start();
        /* what changed: the earlier version is a cell smaller at each side and 1 less in the east */
        const QString kept = hub::earlierGrid(folder + "/grid.grd", folder);
        QDir().mkpath(QFileInfo(kept).path());
        gmt.start("gmt", {"grdmath", "-R9.81/10.29/49.91/50.19", "-I0.01", "-fg", "X", "100", "MUL", "Y", "ADD", "1", "ADD", "X", "10.1", "GT", "SUB", "=", kept});
        CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
        w.hub()->checkFiles();
        m->showChanges(true);
        wait();
        const hub::MapLayer &l = v->layer(1);
        CHECK(l.error.isEmpty() && l.difference && qAbs(l.valueAt(QPointF(10.05, 50.02))) < 1e-3 && qAbs(l.valueAt(QPointF(10.2, 50.02)) - 1) < 1e-3);
        CHECK(std::isnan(l.valueAt(QPointF(9.8, 49.9))) && qAbs(l.high - 1) < 1e-3 && l.low == -l.high);
        QComboBox *compare = nullptr;
        for (QComboBox *b : m->findChildren<QComboBox *>())
          if (b->accessibleName() == "Compare with")
            compare = b;
        CHECK(compare && compare->isVisible() && l.compared == "New minus before");
        for (bool simple : {true, false}) { // in both modes
          w.hub()->setSimple(simple);
          CHECK(compare->isVisible());
        }
        m->showChanges(false);
        wait();
        CHECK(!l.difference && qAbs(v->layer(1).valueAt(QPointF(10.05, 50.02)) - 1056.02) < 0.01);

        /* another grid: that of a run on a part of the files is 5 more */
        const QString more = folder + "/grid_selection.grd", difference = folder + "/difference.grd";
        m->compareWith(more);
        wait();
        CHECK(l.difference && l.compared == "Minus grid_selection" && qAbs(l.valueAt(QPointF(10.05, 50.02)) + 5) < 1e-3);
        auto value = [&](const QString &grid, double x, double y) {
          const QString before = gmt.workingDirectory();
          gmt.setWorkingDirectory(QFileInfo(grid).path()); // grdtrack ends the path of a grid at a blank
          gmt.start("gmt", {"grdtrack", "-G" + QFileInfo(grid).fileName(), "-Z", "-nn"});
          gmt.setWorkingDirectory(before);
          gmt.write(QString("%1 %2\n").arg(x).arg(y).toUtf8());
          gmt.closeWriteChannel();
          CHECK(gmt.waitForFinished(20000));
          bool ok = false;
          const double z = gmt.readAllStandardOutput().trimmed().toDouble(&ok);
          return ok ? z : std::nan("");
        };
        m->saveDifferenceTo(difference);
        wait();
        w.hub()->checkFiles(); // the message stays
        wait();
        bool said = false;
        for (const QLabel *b : m->findChildren<QLabel *>())
          said = said || (b->isVisible() && b->text().contains("Saved difference.grd: grid.grd minus grid_selection.grd."));
        CHECK(said);
        CHECK(QFile::exists(difference) && !QFile::exists(difference + ".part") && qAbs(value(difference, 10.05, 50.02) + 5) < 1e-3);
        const std::atomic<bool> go{false};
        QString error;
        /* where both are, and with the cells of the first */
        CHECK(hub::saveDifference(folder + "/grid.grd", kept, difference, folder, go, &error) && error.isEmpty());
        CHECK(qAbs(value(difference, 10.2, 50.02) - 1) < 1e-3 && qAbs(value(difference, 10.05, 50.02)) < 1e-3 && std::isnan(value(difference, 9.8, 49.9)));
        /* never over a grid of the script, nor over one of the two */
        const qint64 size = QFileInfo(more).size();
        for (const QString &wrong : {folder + "/grid.grd", more}) {
          m->saveDifferenceTo(wrong);
          wait();
        }
        CHECK(qAbs(value(folder + "/grid.grd", 10.05, 50.02) - 1056.02) < 0.01 && QFileInfo(more).size() == size);
        const QString far = folder + "/far.grd"; // somewhere else; and one in metres
        gmt.start("gmt", {"grdmath", "-R0/1/0/1", "-I0.01", "-fg", "X", "=", far});
        CHECK(gmt.waitForFinished(20000) && gmt.exitCode() == 0);
        CHECK(!hub::saveDifference(folder + "/grid.grd", far, difference, folder, go, &error) && error == "the grids do not cover the same area");
        error.clear();
        CHECK(!hub::saveDifference(folder + "/grid.grd", folder + "/amplitude.grd", difference, folder, go, &error) && error == "only one of the grids is in longitude and latitude");
        CHECK(!QFile::exists(difference + ".part"));
        m->compareWith({});
        wait();
        CHECK(!l.difference);
      }
      watchdog.start();
      /* colours of the lines, and a note */
      {
        hub::SurveyItem s;
        s.kind = hub::SurveyItem::Kind::List;
        for (int i = 0; i < 40; i++) {
          hub::SurveyItem f;
          f.path = QString::number(i);
          f.state = i % 2 ? hub::FileState::Processed : hub::FileState::Outdated;
          f.start = i ? QDateTime(QDate(2011, 12, 1).addDays(i / 20), QTime(1, 0), QTimeZone::utc()) : QDateTime();
          f.flagged = i == 39 ? 100 : i / 10.0;
          f.depth = 1000 + i;
          s.items << f;
        }
        hub::MapLegend g;
        CHECK(hub::lineLooks(s, hub::LineColors::One, &g).size() == 40 && g.isEmpty());
        auto looks = hub::lineLooks(s, hub::LineColors::State, &g);
        CHECK(g.entries.size() == 2 && looks["1"].color == looks["3"].color && looks["1"].color != looks["2"].color && looks["2"].about == "out of date");
        looks = hub::lineLooks(s, hub::LineColors::Day, &g);
        CHECK(g.entries.size() == 3 && g.entries.last().second == "not known" && looks["0"].about == "not known" && looks["1"].color != looks["39"].color);
        for (int i = 0; i < 40; i++)
          s.items[i].start = QDateTime(QDate(2011, 12, 1).addDays(i), QTime(1, 0), QTimeZone::utc());
        hub::lineLooks(s, hub::LineColors::Day, &g);
        CHECK(g.entries.isEmpty() && g.low == "2011-12-01" && g.high == "2012-01-09");
        looks = hub::lineLooks(s, hub::LineColors::Flagged, &g); // the bad one leaves the colours to the others
        CHECK(g.high == "3.7 % or more" && looks["39"].color == looks["37"].color && looks["1"].color != looks["20"].color);
        hub::lineLooks(s, hub::LineColors::Depth, &g);
        CHECK(g.low == "1000" && g.high == "1039");
        QString error;
        CHECK(p->setNote({folder + "/b.mb59"}, "check this", &error) && error.isEmpty());
        CHECK(p->tree()->topLevelItem(0)->child(1)->text(2) == "check this");
        QHash<QString, QAction *> colors; // in the menu View
        for (QAction *a : w.findChildren<QAction *>())
          if (a->actionGroup() && a->text().startsWith("By "))
            colors[a->text().remove('&')] = a;
        CHECK(colors.size() == 4 && colors.contains("By State"));
        for (int i = 1; i < 5; i++) {
          const QStringList names = {"", "By State", "By Day", "By Depth", "By Flagged Beams"};
          colors[names[i]]->trigger();
          CHECK(int(m->lineColors()) == i && colors[names[i]]->isChecked());
        }
        colors["By State"]->trigger();
        wait();
        CHECK(!v->legend().isEmpty() && !v->grab().isNull());
        m->setLineColors(hub::LineColors::One);
        CHECK(v->legend().isEmpty());
        v->fit();
      }
      /* zoom to a file, to all, to one without navigation, and with the map closed */
      const QRectF line_a(QPointF(10, 49.9999), QPointF(10.1, 50.0001));
      emit p->zoomWanted({folder + "/a.mb59"});
      CHECK(v->shownArea().contains(line_a) && v->shownArea().width() < 0.2 && !v->shownArea().contains(QPointF(10.05, 50.2)));
      p->tree()->topLevelItem(0)->setSelected(true);
      for (QPushButton *b : p->findChildren<QPushButton *>())
        if (b->text() == "Zoom To")
          b->click();
      CHECK(v->shownArea().contains(line_a) && v->shownArea().contains(QPointF(10.05, 50.05)) && v->selected().size() == 3);
      const QRectF still = v->shownArea();
      emit p->zoomWanted({folder + "/c.mb59"});
      CHECK(v->shownArea() == still);
      /* the lines of the running order are hidden at first, and the choice is kept */
      {
        auto red = [&] {
          const QImage image = w.hub()->canvas()->grab().toImage();
          for (int y = 0; y < image.height(); y++)
            for (int k = 0; k < image.width(); k++)
              if (image.pixelColor(k, y).rgb() == hub::theme::kOrder.rgb())
                return true;
          return false;
        };
        w.hub()->canvas()->fitAll();
        CHECK(!w.hub()->workflow().nodes().isEmpty() && !red());
        for (QAction *a : w.findChildren<QAction *>())
          if (a->text().remove('&') == "Show Running Order")
            for (bool on : {true, false}) {
              CHECK(a->isChecked() != on);
              a->trigger();
              CHECK(red() == on);
              CHECK(QSettings(qEnvironmentVariable("MBHUB_SETTINGS"), QSettings::IniFormat).value("showOrder").toBool() == on);
            }
      }
      for (QAction *x : w.findChildren<QAction *>())
        if (x->text() == "Survey &Map")
          x->trigger();
      CHECK(!v->isVisible());
      emit p->zoomWanted({folder + "/a.mb59"});
      wait();
      CHECK(v->isVisible() && v->shownArea().contains(line_a) && !v->shownArea().contains(QPointF(10.05, 50.2)));
      v->fit();
      m->setBackground({});
    } // closes while it reads

    /* settings: shown when no step is selected, changed there, undone */
    {
      auto *h = new hub::HubWidget;
      h->newScript("#!/bin/bash\n# cell size\nSIZE=50/50m! # meters\nNAME=\"A B\"\nTITLE=$NAME:x\nmbgrid -I a.mb-1 -E$SIZE -Oz\nmbm_grdplot -I z.grd -L$TITLE\necho end\n");
      QTreeWidget *list = nullptr;
      for (QTreeWidget *t : h->findChildren<QTreeWidget *>())
        if (t->accessibleName() == "Settings of the script")
          list = t;
      CHECK(list && !list->isHidden() && list->topLevelItemCount() == 3);
      CHECK(list->topLevelItem(0)->text(1) == "50/50m!" && list->topLevelItem(0)->text(2) == "1");
      CHECK(list->topLevelItem(1)->text(1) == "A B" && list->topLevelItem(1)->text(2) == "2"); // through TITLE
      const QString before = h->workflow().text();
      auto change = [&](int row, const char *value) {
        list->topLevelItem(row)->setText(1, value);
        QCoreApplication::processEvents();
        return h->workflow().text();
      };
      CHECK(change(0, "25/25m!").contains("# cell size\nSIZE=25/25m! # meters\nNAME=\"A B\"\n"));
      const QString now = h->workflow().text();
      CHECK(change(0, "25 25") == now && list->topLevelItem(0)->text(1) == "25/25m!"); // $SIZE has no quotes
      CHECK(change(1, "My survey; 1").contains("NAME=\"My survey; 1\"\n"));
      CHECK(change(1, "").contains("NAME=\nTITLE"));
      h->undo();
      h->undo();
      h->undo();
      CHECK(h->workflow().text() == before);
      h->canvas()->selectNode(0);
      CHECK(list->isHidden());
      delete h;
    }

    hub->canvas()->selectNode(6);
    CHECK(hub->canvas()->selectedNode() == 6);
    auto named = [hub](const char *name) {
      for (QTreeWidget *t : hub->findChildren<QTreeWidget *>())
        if (t->accessibleName() == name)
          return t;
      return static_cast<QTreeWidget *>(nullptr);
    };
    auto button = [hub](const char *text) {
      for (QPushButton *b : hub->findChildren<QPushButton *>())
        if (b->text() == text)
          return b;
      return static_cast<QPushButton *>(nullptr);
    };
    auto action = [hub](const char *text) {
      for (QAction *x : hub->findChildren<QAction *>())
        if (x->text() == text)
          return x;
      return static_cast<QAction *>(nullptr);
    };
    auto runButton = [hub] {
      for (QToolButton *b : hub->findChildren<QToolButton *>())
        if (b->accessibleName() == "Run")
          return b;
      return static_cast<QToolButton *>(nullptr);
    };
    auto field = [hub](const char *start) {
      for (QLineEdit *l : hub->findChildren<QLineEdit *>())
        if (l->placeholderText().startsWith(start) || l->accessibleName() == start)
          return l;
      return static_cast<QLineEdit *>(nullptr);
    };
    QTreeWidget *used = named("Options of this step"), *available = named("Options to add");
    CHECK(used->topLevelItemCount() == 6 && available->topLevelItemCount() == 10);
    const QString before = hub->workflow().text();

    /* an option far down in a long list is chosen when another node is selected */
    field("Search")->setText("e");
    available->setCurrentItem(available->topLevelItem(available->topLevelItemCount() - 1));
    for (int i : {0, 10, 5, 6})
      hub->canvas()->selectNode(i);

    /* search, add with a value, remove, undo */
    field("Search")->setText("no data exist border");
    CHECK(available->topLevelItemCount() >= 1);
    field("Search")->setText("--clip");
    CHECK(available->topLevelItem(0)->text(0) == "--clip, -C");
    hub->options()->setStyle(hub::OptionStyle::Short);
    CHECK(available->topLevelItem(0)->text(0) == "-C" && used->topLevelItem(0)->text(0) == "-A");
    available->setCurrentItem(available->topLevelItem(0));
    CHECK(!button("Add Option")->isEnabled()); // the value is missing
    field("Value of the new option")->setText("10/2");
    CHECK(button("Add Option")->isEnabled());
    if (argc > 3)
      CHECK((QApplication::processEvents(), host.grab().save(argv[3])));
    button("Add Option")->click();
    CHECK(hub->workflow().text().contains("-OMeteor_M86-1C_75m_bathy_F5 -C10/2\n") && hub->isModified());
    CHECK(hub->canvas()->selectedNode() == 6 && used->topLevelItemCount() == 7);
    CHECK(!button("Remove Option")->isEnabled());
    used->setCurrentItem(used->topLevelItem(5)); // the output: the plot loses its grid
    /* the later steps still use the old name: asked, and one undo for all of it */
    int asked = 0;
    auto answer = [&](const char *text) {
      auto *t = new QTimer(hub);
      QObject::connect(t, &QTimer::timeout, t, [t, text, &asked] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
          for (QAbstractButton *b : box->buttons())
            if (b->text() == text) {
              CHECK(box->informativeText().contains("Step 10, ") && box->informativeText().contains(".grd to grid.grd"));
              asked++;
              t->deleteLater();
              b->click();
              return;
            }
      });
      t->start(20);
    };
    const QString with_clip = hub->workflow().text();
    answer("Change There Too");
    button("Remove Option")->click();
    CHECK(asked == 1 && hub->workflow().nodes()[6].outputs[0].file == "grid.grd" && hub->workflow().nodes()[9].inputs[0].linked);
    CHECK(hub->workflow().nodes()[9].inputs[0].file == "grid.grd");
    hub->undo();
    CHECK(hub->workflow().text() == with_clip);
    used->setCurrentItem(used->topLevelItem(5));
    answer("Only Here");
    button("Remove Option")->click();
    CHECK(asked == 2 && hub->workflow().nodes()[6].outputs[0].file == "grid.grd" && !hub->workflow().nodes()[9].inputs[0].linked);
    used->topLevelItem(0)->setText(1, "3"); // as typed into the value
    QApplication::processEvents();
    CHECK(hub->workflow().nodes()[6].title == "Grid amplitude");
    for (int i = 0; i < 3; i++)
      hub->undo();
    CHECK(hub->workflow().text() == before && !hub->isModified());
    hub->redo();
    hub->undo();
    hub->canvas()->selectNode(6);

    QApplication::processEvents();
    if (argc > 2) // a picture of the window, to look at
      CHECK(host.grab().save(argv[2]));

    QGraphicsItem *moved = hub->canvas()->scene()->selectedItems().value(0);
    CHECK(moved != nullptr);
    moved->setPos(1234, 567);
    CHECK(hub->isModified());
    CHECK(hub->saveScript(script, &error) && !hub->isModified());
    CHECK(QFile::exists(script + ".mbhub"));

    hub::HubWidget again; // two at once
    CHECK(again.openScript(script, &error));
    CHECK(again.workflow().nodes()[6].position == QPointF(1234, 567));
    CHECK(!again.canvas()->image(1).isNull());
    CHECK(hub->openScript(script, &error)); // open again in the same widget

    /* every node selected once when its window closes, and when another script replaces it */
    for (int i = 0; i < 11; i++) {
      auto *closing = new hub::HubWidget;
      CHECK(closing->openScript(script, &error));
      closing->canvas()->selectNode(i);
      CHECK(closing->openScript(script, &error) && closing->canvas()->selectedNode() == -1);
      closing->canvas()->selectNode(i);
      CHECK(closing->canvas()->selectedNode() == i);
      delete closing;
    }

    watchdog.start();
    /* a run: the state of each step, no changes meanwhile, out of date after a change */
    const QString steps = dir.filePath("steps.cmd");
    {
      QFile f(steps);
      CHECK(f.open(QIODevice::WriteOnly));
      f.write("sleep 0.3\nls -a\nfalse\necho never\n");
    }
    CHECK(hub->openScript(steps, &error) && hub->folder() == QFileInfo(steps).absolutePath());
    QEventLoop loop;
    QObject::connect(hub->runner(), &hub::Runner::finished, &loop, &QEventLoop::quit);
    hub->canvas()->selectNode(1);
    if (can_run) {
      hub->runAll();
      CHECK(hub->isRunning() && !runButton()->isEnabled() && button("Stop")->isEnabled());
      CHECK(hub->result(3).state == hub::NodeState::Waiting && !hub->openScript(script, &error));
      used->setCurrentItem(used->topLevelItem(0));
      CHECK(!button("Remove Option")->isEnabled());
      loop.exec();
      CHECK(hub->result(1).state == hub::NodeState::Done && hub->result(2).state == hub::NodeState::Failed);
      CHECK(hub->result(3).state == hub::NodeState::None && hub->output()->text().contains("steps.cmd"));
      CHECK(button("Remove Option")->isEnabled());
      button("Remove Option")->click();
      CHECK(hub->workflow().text().contains("\nls\n") && hub->result(1).state == hub::NodeState::Outdated);
      CHECK(hub->result(0).state == hub::NodeState::Done);
      hub->canvas()->selectNode(1);
      hub->runSelected();
      loop.exec();
      CHECK(hub->result(1).state == hub::NodeState::Done);
    } else { // no bash: scripts can be made and changed, but not run
      hub->runAll();
      CHECK(!hub->isRunning() && !button("Stop")->isEnabled() && hub->result(0).state == hub::NodeState::None);
    }
    if (argc > 4)
      CHECK((QApplication::processEvents(), host.grab().save(argv[4])));

    /* several steps: Shift and a click, or a frame */
    {
      QFile f(steps);
      CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      f.write("echo one\necho two\necho three\necho four\n");
    }
    CHECK(hub->openScript(steps, &error));
    {
      hub::Canvas *c = hub->canvas();
      c->fitAll();
      QApplication::processEvents();
      auto mouse = [c](QEvent::Type type, const QPoint &at, Qt::KeyboardModifiers m) {
        QMouseEvent e(type, at, c->viewport()->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, m);
        QApplication::sendEvent(c->viewport(), &e);
      };
      auto click = [&](int node, Qt::KeyboardModifiers m) {
        const QPoint at = c->mapFromScene(hub->workflow().nodes()[node].position + QPointF(60, 12));
        mouse(QEvent::MouseButtonPress, at, m);
        mouse(QEvent::MouseButtonRelease, at, m);
      };
      click(3, Qt::NoModifier);
      click(1, Qt::ShiftModifier);
      CHECK(c->selectedNodes() == QVector<int>({1, 3}) && c->selectedNode() == -1);
      click(0, Qt::ControlModifier);
      click(3, Qt::ShiftModifier);
      CHECK(c->selectedNodes() == QVector<int>({0, 1}) && !action("Run From Here")->isEnabled());
      CHECK(!hub->moveSelected(1) && hub->notice().contains("single step"));
      click(3, Qt::ShiftModifier);
      if (can_run) {
        action("Run 3 Steps")->trigger();
        loop.exec();
        CHECK(hub->result(0).state == hub::NodeState::Done && hub->result(1).state == hub::NodeState::Done);
        CHECK(hub->result(2).state == hub::NodeState::None && hub->result(3).state == hub::NodeState::Done);
      }
      CHECK(c->selectedNodes().size() == 3); // kept, to run them again
      c->selectNode(-1);
      CHECK(c->selectedNodes().isEmpty());
      const QRect all = c->mapFromScene(c->scene()->itemsBoundingRect()).boundingRect().adjusted(-6, -6, 6, 6);
      mouse(QEvent::MouseButtonPress, all.topLeft(), Qt::ShiftModifier);
      mouse(QEvent::MouseMove, all.center(), Qt::ShiftModifier);
      mouse(QEvent::MouseMove, all.bottomRight(), Qt::ShiftModifier);
      mouse(QEvent::MouseButtonRelease, all.bottomRight(), Qt::ShiftModifier);
      CHECK(c->selectedNodes().size() == 4 && c->dragMode() == QGraphicsView::ScrollHandDrag);
      c->selectNodes({1, 2});
      hub->deleteSelected();
      CHECK(hub->workflow().text() == "echo one\necho four\n");
      hub->undo();
      CHECK(hub->workflow().text() == "echo one\necho two\necho three\necho four\n");
      c->selectNodes({0, 1, 2, 3});
      hub->deleteSelected();
      CHECK(hub->workflow().nodes().isEmpty());
    }

    /* a wrong value: red in the list, and the run does not start unless asked for */
    {
      QFile f(steps);
      CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      f.write("true\nmbgrid -I a -Eabc -O b\n");
    }
    CHECK(hub->openScript(steps, &error));
    hub->canvas()->selectNode(1);
    CHECK(used->topLevelItem(1)->foreground(1).color() == QColor("#c62828") && used->topLevelItem(1)->toolTip(1).contains("abc"));
    CHECK(used->topLevelItem(0)->toolTip(1).isEmpty());
    hub->canvas()->selectNode(0);
    hub->runAll();
    CHECK(!hub->isRunning() && hub->result(0).state == hub::NodeState::None && hub->result(1).state == hub::NodeState::Failed);
    CHECK(hub->notice().contains("Step 2, mbgrid") && hub->canvas()->selectedNode() == 1);
    hub->canvas()->selectNode(0);
    if (can_run) {
      hub->runSelected(); // the step before it is in order
      loop.exec();
      CHECK(hub->result(0).state == hub::NodeState::Done && hub->notice().isEmpty());
    }

    /* the same for an input file that is not there */
    {
      QFile f(steps);
      CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      f.write("true\nmbm_grdplot -Inofile.grd\n");
    }
    CHECK(hub->openScript(steps, &error));
    hub->runAll();
    CHECK(!hub->isRunning() && hub->result(1).state == hub::NodeState::Failed && hub->notice().contains("nofile.grd is not there"));

    /* zones: bands around the steps, folded to a box and back */
    {
      hub::HubWidget h;
      h.resize(1000, 700);
      h.show();
      h.setFolder(dir.path());
      const QString text = "true 0\ntrue 1\ntrue 2\ntrue 3\ntrue 4\n";
      h.newScript(text);
      hub::Canvas *c = h.canvas();
      using Part = hub::Canvas::ZonePart;
      auto at = [&](int node) { return h.workflow().nodes()[node].position; };
      auto click = [&](QPointF scene, QPointF to = {}) {
        const QPointF a = c->mapFromScene(scene), b = to.isNull() ? a : QPointF(c->mapFromScene(to));
        for (const auto &[type, p] : {std::pair(QEvent::MouseButtonPress, a), std::pair(QEvent::MouseMove, b), std::pair(QEvent::MouseButtonRelease, b)}) {
          QMouseEvent e(type, p, c->viewport()->mapToGlobal(p), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
          QApplication::sendEvent(c->viewport(), &e);
        }
      };
      CHECK(!c->zonesOverlap() && c->selectedZone() == -1);
      CHECK(h.startZone(1, "Middle") && h.startZone(3, "End") && !h.startZone(3, "End"));
      CHECK(h.workflow().zones().size() == 2 && !c->zonesOverlap()); // placed anew, side by side
      CHECK(at(0).x() < at(1).x() && at(2).x() < at(3).x());
      CHECK(h.endZone(3) && h.workflow().zones()[1].last == 3 && !c->zonesOverlap());
      c->arrange();
      CHECK(!c->zonesOverlap() && at(3).x() < at(4).x());
      h.foldZones(true); // the step behind the zones stays in view
      CHECK(!c->zonesOverlap() && c->isShown(4) && !c->isShown(3));
      h.foldZones(false);
      CHECK(!h.makeZone(2, 4, "Two") && h.makeZone(4, 4, "Last") && h.workflow().zones().size() == 3);
      h.undo();
      h.undo();
      CHECK(h.workflow().zones().size() == 2 && h.workflow().zones()[1].last == 4);
      c->arrange();
      c->selectNodes({1, 2});
      CHECK(c->selectedZone() == 0);
      c->selectNodes({2, 3});
      CHECK(c->selectedZone() == -1);
      c->fitAll();

      const QVector<QPointF> places = {at(0), at(1), at(2), at(3), at(4)};
      click(c->zonePoint(0, Part::Fold));
      CHECK(h.workflow().zones()[0].folded && !c->isShown(1) && !c->isShown(2) && c->isShown(3) && !c->selectedNodes().contains(2));
      CHECK(!c->zonesOverlap());
      QKeyEvent every(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier);
      QApplication::sendEvent(c, &every);
      CHECK(c->selectedNodes() == QVector<int>({0, 3, 4})); // what is seen
      CHECK(!c->image().isNull());
      const QString file = dir.filePath("zones.sh");
      CHECK(h.saveScript(file, &error));
      hub::HubWidget again;
      CHECK(again.openScript(file, &error) && again.workflow().zones()[0].folded && !again.canvas()->isShown(1));
      CHECK(h.renameZone(0, "Centre") && h.workflow().zones()[0].folded); // stays folded
      click(c->zonePoint(0, Part::Fold));
      CHECK(c->isShown(1) && QVector<QPointF>({at(0), at(1), at(2), at(3), at(4)}) == places);
      h.foldZones(true);
      CHECK(!c->isShown(1) && !c->isShown(4));
      c->pointAt(4); // unfolds it
      CHECK(c->isShown(4) && !c->isShown(1) && c->selectedNode() == 4);
      CHECK(h.removeZone(0) && c->isShown(1) && h.workflow().zones().size() == 1 && h.workflow().nodes().size() == 5);
      h.undo();
      CHECK(h.workflow().zones().size() == 2);
      h.foldZones(false);

      /* a drag of the head moves the steps */
      c->arrange();
      c->fitAll();
      const QPointF a = at(3), b = at(4), other = at(1), head = c->zonePoint(1, Part::Head);
      click(head, head + QPointF(0, 200));
      CHECK(at(3).y() > a.y() + 150 && at(4) - b == at(3) - a && at(1) == other);

      /* the buttons run the zone, or it and the rest */
      auto finish = [&] {
        QEventLoop loop;
        QObject::connect(h.runner(), &hub::Runner::finished, &loop, &QEventLoop::quit);
        QCoreApplication::processEvents();
        if (h.isRunning())
          loop.exec();
      };
      auto done = [&] {
        QString s;
        for (int i = 0; i < h.workflow().nodes().size(); i++)
          s += h.result(i).state == hub::NodeState::Done ? 'x' : '-';
        return s;
      };
      if (can_run) {
        c->fitAll();
        click(c->zonePoint(1, Part::Run));
        finish();
        CHECK(done() == "---xx");
        click(c->zonePoint(0, Part::RunOn));
        finish();
        CHECK(done() == "-xxxx");
        h.foldZones(true); // a run in folded zones keeps them so
        h.runZone(0, false);
        finish();
        CHECK(done() == "-xx--" && h.result(3).state == hub::NodeState::Outdated && !c->isShown(1)); // the zone after it is to run again
      }
      c->selectNode(-1);
      while (h.undoStack()->canUndo())
        h.undo();
      CHECK(h.workflow().text() == text && c->isShown(1) && c->isShown(4));
      CHECK(h.suggestZones() && h.workflow().zones().size() == 1 && !h.suggestZones());
    }

    auto *closing = new hub::HubWidget; // closed in the middle of a run
    CHECK(closing->openScript(steps, &error) && closing->run(0, 0) == can_run);
    delete closing;
    app.quit();
  });
  app.exec();
  /* every program with described files has a kind of work, and so a colour */
  hub::Catalog all;
  CHECK(all.load());
  int described = 0;
  for (const QString &name : all.names())
    if (!all.command(name)->described.isEmpty() && name != "bash" && ++described && hub::workOf(name) == hub::Work::Other) {
      printf("no kind of work: %s\n", qPrintable(name));
      failures++;
    }
  CHECK(described > 90);

  printf("%d failures\n", failures);
  return failures != 0;
}
