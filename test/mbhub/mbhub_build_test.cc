/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_build_test.cc  26/12/2026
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
/* Builds a workflow from nothing with the mouse and the commands of the window, and takes it back.
 * Optional arguments: where to save the script, and a picture of the window. */
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTimer>
#include <QUndoStack>

#include "hub_add.h"
#include "hub_canvas.h"
#include "hub_options.h"
#include "hub_widget.h"
#include "hub_window.h"

static int failures = 0;
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

using namespace hub;

static void mouse(Canvas *c, QEvent::Type type, QPointF scene, Qt::MouseButton b = Qt::LeftButton) {
  const QPointF at = c->mapFromScene(scene);
  QMouseEvent e(type, at, c->viewport()->mapToGlobal(at), b, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, {});
  QApplication::sendEvent(c->viewport(), &e);
}

static void drag(Canvas *c, QPointF a, QPointF b) {
  mouse(c, QEvent::MouseButtonPress, a);
  mouse(c, QEvent::MouseMove, (a + b) / 2);
  mouse(c, QEvent::MouseMove, b);
  mouse(c, QEvent::MouseButtonRelease, b);
  QApplication::processEvents(); // the change follows after the event
}

/* answers the next window: search for this, then accept or cancel */
static void answer(const QString &search, bool accept = true, int *rows = nullptr) {
  QTimer::singleShot(5, [=] {
    auto *d = qobject_cast<AddDialog *>(QApplication::activeModalWidget());
    if (!d) { // not open yet
      answer(search, accept, rows);
      return;
    }
    d->findChild<QLineEdit *>()->setText(search);
    if (rows)
      *rows = d->findChild<QListWidget *>()->count();
    accept ? d->accept() : d->reject();
  });
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  QApplication app(argc, argv);
  QTemporaryDir own_settings;
  if (qEnvironmentVariableIsEmpty("MBHUB_SETTINGS")) // not those of the person who runs it
    qputenv("MBHUB_SETTINGS", (own_settings.path() + "/settings.ini").toLocal8Bit());
  QTimer::singleShot(10000, [] {
    printf("no end after 10 s\n");
    fflush(stdout);
    _Exit(2);
  });
  QTemporaryDir dir;
  QTimer::singleShot(0, [&] {
    HubWindow window;
    window.hub()->setSimple(false);
    window.resize(1500, 900);
    window.show();
    HubWidget *hub = window.hub();
    Canvas *c = hub->canvas();
    hub->options()->setStyle(OptionStyle::Long);
    auto text = [hub] { return hub->workflow().text(); };
    CHECK(!hub->addCommand(-1, "mbgrid") && !hub->notice().isEmpty()); // nothing open
    hub->newScript();
    CHECK(hub->isOpen() && hub->path().isEmpty() && !hub->isModified() && text() == "#!/bin/bash\n");

    /* the first steps with the window, by purpose */
    answer("make datalist");
    hub->chooseStep();
    CHECK(text() == "#!/bin/bash\nmbm_makedatalist -S.all\n" && c->selectedNode() == 0);
    answer("mbpreprocess", false);
    hub->chooseStep();
    CHECK(hub->workflow().nodes().size() == 1);
    /* before the first step, without and with a selected one */
    c->selectNode(-1);
    answer("mbinfo");
    hub->chooseStepBefore();
    CHECK(hub->workflow().nodes().size() == 2 && hub->workflow().nodes()[0].command == "mbinfo" && c->selectedNode() == 0);
    CHECK(!QRectF(hub->workflow().nodes()[0].position, QSizeF(180, 60)).intersects(QRectF(hub->workflow().nodes()[1].position, QSizeF(180, 60))));
    hub->undo();
    c->selectNode(0);
    answer("mbinfo");
    hub->chooseStepBefore();
    CHECK(hub->workflow().nodes().size() == 2 && hub->workflow().nodes()[1].command == "mbm_makedatalist");
    hub->undo();
    c->selectNode(0);
    CHECK(text() == "#!/bin/bash\nmbm_makedatalist -S.all\n");
    /* a typed line is added as it is; it is connected only by the files that it names */
    {
      const QString base = text(), first = "mbdatalist -I datalist.mb-1 -Z", typed = "mbbackangle -I datalist.mb-1 -A1 -Q", other = "mbgrid -E75/75m! -O a_map";
      for (const QString &line : {first, typed, other}) {
        c->selectNode(int(hub->workflow().nodes().size()) - 1);
        answer(line);
        hub->chooseStep();
      }
      CHECK(text() == base + first + "\n" + typed + "\n" + other + "\n" && hub->workflow().wires().size() > 0);
      hub->undo();
      hub->undo();
      c->selectNode(int(hub->workflow().nodes().size()) - 1);
      answer(typed);
      hub->chooseStepBefore();
      CHECK(text() == base + typed + "\n" + first + "\n");
      hub->undo();
      hub->undo();
      c->selectNode(0);
      CHECK(text() == base);
    }
    /* the program was replaced while the window is open */
    {
      const QString program = dir.filePath("program");
      auto write = [&program](const QByteArray &t, int seconds) {
        QFile f(program);
        CHECK(f.open(QIODevice::WriteOnly) && f.write(t) == t.size() && f.flush() && f.setFileTime(QDateTime::currentDateTime().addSecs(seconds), QFileDevice::FileModificationTime));
      };
      write("old", -100);
      window.watchProgram(program);
      window.checkProgram();
      CHECK(hub->warning().isEmpty());
      QFile::remove(program); // just being written
      window.checkProgram();
      CHECK(hub->warning().isEmpty());
      write("new", 0);
      window.checkProgram();
      CHECK(hub->warning().contains("older version"));
      hub->setWarning({});
      window.watchProgram(program);
    }
    /* a wire that ends on the empty canvas asks for the next step: only the commands that can read it */
    int rows = 0;
    answer("", false, &rows);
    drag(c, c->pinPoint(0, 0, true), c->pinPoint(0, 0, true) + QPointF(150, 90));
    int readers = 0;
    Catalog all;
    all.load();
    for (const QString &name : all.names())
      readers += commandAccepts(*all.command(name), "datalist");
    CHECK(rows == readers && readers > 30 && readers < all.names().size() && hub->workflow().nodes().size() == 1);
    answer("mbmakeplatform");
    const QPointF there = c->pinPoint(0, 0, true) + QPointF(150, 90);
    drag(c, c->pinPoint(0, 0, true), there);
    CHECK(text().endsWith("mbmakeplatform --platform-type-surface-vessel --output=platform.plf --swath=datalist.mb-1\n"));
    CHECK(hub->workflow().nodes().size() == 2 && (hub->workflow().nodes()[1].position - there).manhattanLength() < 3);
    CHECK(hub->addCommand(1, "mbpreprocess"));
    CHECK(text().endsWith("mbpreprocess --platform-file=platform.plf --input=datalist.mb-1\n")); // the selected step gives the platform
    CHECK(hub->workflow().nodes()[2].inputs.size() == 2 && hub->workflow().nodes()[2].inputs[0].linked);
    CHECK(hub->addCommand(2, "mbm_makedatalist"));
    CHECK(text().endsWith("mbm_makedatalist -S.mb59 -Odatalist_2.mb-1\n"));
    CHECK(hub->addCommand(3, "mbgrid") && text().endsWith("mbgrid --data-type=2 --output=bathymetry --input=datalist_2.mb-1\n"));
    CHECK(hub->addCommand(4, "mbm_grdplot") && text().endsWith("mbm_grdplot -Ibathymetry.grd\n"));
    CHECK(hub->addCommand(5, "bash") && text().endsWith("bash bathymetry.grd.cmd\n"));
    CHECK(hub->notice().isEmpty() && hub->isModified());
    /* nodes do not lie on each other */
    const QVector<Node> &n = hub->workflow().nodes();
    for (int i = 0; i < n.size(); i++)
      for (int k = 0; k < i; k++)
        CHECK(!QRectF(n[i].position, QSizeF(270, 70)).intersects(QRectF(n[k].position, QSizeF(270, 70))));
    const QString built = text();
    c->fitAll();
    if (argc > 2)
      CHECK((QApplication::processEvents(), window.grab().save(argv[2])));
    QString error;
    const QString path = argc > 1 ? QString(argv[1]) : dir.filePath("built.sh");
    CHECK(hub->saveScript(path, &error) && !hub->isModified());
#ifdef Q_OS_UNIX // Windows has no such permission
    CHECK(QFileInfo(path).isExecutable());
#endif
    CHECK(hub->folder() == QFileInfo(path).absolutePath());

    /* nodes pulled with the mouse beyond every edge of the drawing: the view must not scroll under the mouse */
    for (const double zoom : {0.0, 1.0, 2.5}) {
      for (int node : {0, 3, 6})
        for (const QPointF far : {QPointF(900, 0), QPointF(-900, 0), QPointF(0, 700), QPointF(0, -700), QPointF(600, 500)}) {
          c->arrange(); // no node on the one to pull
          if (zoom > 0)
            c->setTransform(QTransform::fromScale(zoom, zoom));
          else
            c->fitAll();
          c->centerOn(hub->workflow().nodes()[node].position);
          const QPointF grip(120, 12), start = hub->workflow().nodes()[node].position;
          const QPoint press = c->mapFromScene(start + grip);
          auto send = [&](QEvent::Type type, QPoint at) {
            QMouseEvent e(type, at, c->viewport()->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, {});
            QApplication::sendEvent(c->viewport(), &e);
          };
          send(QEvent::MouseButtonPress, press);
          for (int k = 1; k <= 20; k++)
            send(QEvent::MouseMove, press + (far * k / 20).toPoint());
          const QPointF now = hub->workflow().nodes()[node].position, wanted = start + far / c->transform().m11();
          CHECK((now - wanted).manhattanLength() < 4 / c->transform().m11());
          send(QEvent::MouseButtonRelease, press + far.toPoint());
          QApplication::processEvents();
          CHECK(hub->workflow().nodes()[node].position == now);
          CHECK(c->sceneRect().contains(QRectF(now, QSizeF(270, 60)))); // can be scrolled to
        }
    }
    CHECK(text() == built && hub->isModified());
    {
      c->arrange(); // the room above a node, where its clock is, is not the node
      c->selectNode(1);
      const QPointF above = hub->workflow().nodes()[1].position + QPointF(20, -15);
      mouse(c, QEvent::MouseButtonPress, above);
      mouse(c, QEvent::MouseButtonRelease, above);
      CHECK(c->selectedNode() == -1);
    }
    const QPointF kept = hub->workflow().nodes()[1].position;
    CHECK(hub->saveScript(path, &error));

    /* a wire with the mouse, both ways, onto a node and onto a pin */
    CHECK(hub->addCommand(4, "mbgrid") && hub->workflow().nodes()[5].outputs[0].file == "bathymetry_2.grd");
    c->fitAll();
    drag(c, c->pinPoint(5, 0, true), c->pinPoint(6, 0, false));
    CHECK(text().contains("mbm_grdplot -Ibathymetry_2.grd\n"));
    drag(c, c->pinPoint(6, 0, false), c->pinPoint(4, 0, true));
    CHECK(text().contains("mbm_grdplot -Ibathymetry.grd\n"));
    drag(c, c->pinPoint(5, 0, true), hub->workflow().nodes()[6].position + QPointF(130, 20));
    CHECK(text().contains("mbm_grdplot -Ibathymetry_2.grd\n"));
    const QString before = text();
    drag(c, c->pinPoint(5, 0, true), c->pinPoint(2, 0, false)); // a grid is no swath data
    CHECK(text() == before && hub->notice().contains("cannot read"));
    drag(c, c->pinPoint(5, 0, true), c->pinPoint(5, 0, true) + QPointF(3, 3)); // only a click
    CHECK(text() == before && c->selectedNode() == 5);
    mouse(c, QEvent::MouseButtonPress, c->pinPoint(5, 0, true)); // the workflow changes while a wire is drawn
    CHECK(hub->moveSelected(-1) || true);
    mouse(c, QEvent::MouseButtonRelease, QPointF(0, 0));
    QApplication::processEvents();
    while (hub->undoStack()->canUndo() && text() != before)
      hub->undo();
    CHECK(text() == before);

    /* right click on a wire: Disconnect */
    int wire = -1;
    for (int i = 0; i < hub->workflow().wires().size(); i++)
      if (hub->workflow().wires()[i].to == 6 && !hub->workflow().wires()[i].isOrder())
        wire = i;
    CHECK(hub->disconnectWire(wire) && text().contains("mbm_grdplot\n") && hub->workflow().nodes()[6].inputs[0].file.isEmpty());

    /* delete with the key, double, edit, move */
    c->selectNode(5);
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Backspace, {});
    QApplication::sendEvent(c, &key);
    QApplication::processEvents();
    CHECK(!text().contains("bathymetry_2") && hub->workflow().nodes().size() == 7);
    c->selectNode(0);
    hub->duplicateSelected();
    CHECK(hub->workflow().nodes().size() == 8 && c->selectedNode() == 1);
    CHECK(hub->replaceSelected("echo one\necho two") && hub->workflow().nodes().size() == 9);
    CHECK(hub->moveSelected(1) && text().contains("echo two\necho one\n") && c->selectedNode() == 2);
    CHECK(!hub->replaceSelected("if") && !hub->notice().isEmpty());

    /* all taken back and done again */
    const QString end = text();
    while (hub->undoStack()->canUndo())
      hub->undo();
    CHECK(text() == "#!/bin/bash\n" && hub->workflow().nodes().isEmpty());
    while (hub->undoStack()->canRedo())
      hub->redo();
    CHECK(text() == end);
    while (hub->undoStack()->canUndo() && text() != built)
      hub->undo();
    CHECK(text() == built && !hub->isModified()); // as saved
    CHECK((hub->workflow().nodes()[1].position - kept).manhattanLength() < 3);
    CHECK(hub->openScript(path, &error) && text() == built);
    while (!hub->workflow().nodes().isEmpty()) { // down to nothing
      c->selectNode(0);
      hub->deleteSelected();
    }
    CHECK(text() == "#!/bin/bash\n");
    hub->newScript(); // without a question about saving when the window closes
    app.quit();
  });
  app.exec();
  printf("%d failures\n", failures);
  return failures != 0;
}
