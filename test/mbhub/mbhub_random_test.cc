/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_random_test.cc  26/12/2026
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
/* Random actions with mouse and keyboard on the canvas: nothing may crash, and the script must
 * stay one that is read as it is shown. Never runs a script.
 * Arguments: script, seed, seconds. */
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QUndoStack>
#include <QWheelEvent>

#include "hub_add.h"
#include "hub_canvas.h"
#include "hub_options.h"
#include "hub_widget.h"

using namespace hub;

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  QApplication app(argc, argv);
  const int seconds = argc > 3 ? atoi(argv[3]) : 4;
  QRandomGenerator r(argc > 2 ? uint(atoi(argv[2])) : 1u);
  QTimer::singleShot((seconds + 20) * 1000, [] {
    printf("no end\n");
    _Exit(2);
  });
  int failures = 0, actions = 0, dialogs = 0, menus = 0, changes = 0;
  HubWidget hub;
  hub.resize(1100, 700);
  hub.show();
  Canvas *c = hub.canvas();
  QString error;
  if (!hub.openScript(argv[1], &error)) {
    printf("%s\n", qPrintable(error));
    return 1;
  }
  /* windows and menus that open are answered */
  static const char *words[] = {"mbgrid", "mbprocess", "plot", "", "list", "echo \"a b\"", "if", "mbinfo -I x", "cat <<EOF", "ls; pwd"};
  QTimer closer;
  QObject::connect(&closer, &QTimer::timeout, [&] {
    if (QWidget *menu = QApplication::activePopupWidget()) {
      menus++;
      menu->close();
    }
    else if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
      dialogs++;
      if (auto *line = d->findChild<QLineEdit *>())
        line->setText(words[r.bounded(10)]);
      if (r.bounded(3) && d->findChild<QPushButton *>()->isEnabled())
        d->accept();
      else
        d->reject();
    }
  });
  closer.start(1);
  auto mouse = [&](QEvent::Type type, QPoint at, Qt::MouseButton b) {
    QMouseEvent e(type, at, c->viewport()->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : b,
                  type == QEvent::MouseButtonRelease ? Qt::NoButton : b, {});
    QApplication::sendEvent(c->viewport(), &e);
  };
  auto somewhere = [&] { // often on a pin or a node, also outside of the view
    const QVector<Node> &n = hub.workflow().nodes();
    if (!n.isEmpty() && r.bounded(4)) {
      const int i = r.bounded(int(n.size()));
      const bool out = r.bounded(2);
      const int pins = int((out ? n[i].outputs : n[i].inputs).size());
      if (pins && r.bounded(2))
        return c->mapFromScene(c->pinPoint(i, r.bounded(pins), out));
      return c->mapFromScene(n[i].position + QPointF(r.bounded(270), r.bounded(80)));
    }
    return QPoint(r.bounded(1300) - 200, r.bounded(900) - 200);
  };
  auto tree = [&](const char *name) {
    for (QTreeWidget *t : hub.findChildren<QTreeWidget *>())
      if (t->accessibleName() == name)
        return t;
    return static_cast<QTreeWidget *>(nullptr);
  };
  QElapsedTimer clock;
  clock.start();
  QString last = hub.workflow().text();
  while (clock.elapsed() < seconds * 1000 && !failures) {
    actions++;
    switch (r.bounded(16)) {
    case 0: case 1: case 2: case 3: case 4: { // drag
      mouse(QEvent::MouseButtonPress, somewhere(), Qt::LeftButton);
      for (int k = r.bounded(6); k >= 0; k--)
        mouse(QEvent::MouseMove, somewhere(), Qt::LeftButton);
      if (r.bounded(20)) // sometimes the release is lost
        mouse(QEvent::MouseButtonRelease, somewhere(), Qt::LeftButton);
      break;
    }
    case 5: {
      const QPoint at = somewhere();
      mouse(QEvent::MouseButtonPress, at, Qt::LeftButton);
      mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton);
      mouse(QEvent::MouseButtonDblClick, at, Qt::LeftButton);
      mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton);
      break;
    }
    case 6: {
      const QPoint at = somewhere();
      QContextMenuEvent e(QContextMenuEvent::Mouse, at, c->viewport()->mapToGlobal(at));
      QApplication::sendEvent(c->viewport(), &e);
      break;
    }
    case 7: {
      static const int keys[] = {Qt::Key_Up, Qt::Key_Down, Qt::Key_Escape, Qt::Key_Delete, Qt::Key_Left, Qt::Key_Right};
      QKeyEvent e(QEvent::KeyPress, keys[r.bounded(6)], {});
      QApplication::sendEvent(c, &e);
      break;
    }
    case 8: hub.moveSelected(r.bounded(2) ? 1 : -1); break;
    case 9: hub.duplicateSelected(); break;
    case 10: case 11: hub.undo(); break;
    case 12: hub.redo(); break;
    case 13: {
      const int wires = int(hub.workflow().wires().size());
      if (wires)
        hub.disconnectWire(r.bounded(wires));
      break;
    }
    case 14: { // options
      QTreeWidget *t = tree(r.bounded(2) ? "Options of this step" : "Options to add");
      if (t->topLevelItemCount()) {
        t->setCurrentItem(t->topLevelItem(r.bounded(t->topLevelItemCount())));
        for (QLineEdit *l : hub.findChildren<QLineEdit *>())
          if (l->accessibleName() == "Value of the new option" && l->isEnabled())
            l->setText(words[r.bounded(10)]);
        for (QPushButton *b : hub.options()->findChildren<QPushButton *>())
          if (b->isEnabled() && r.bounded(2)) {
            b->click();
            break;
          }
      }
      break;
    }
    case 15: {
      if (r.bounded(3) == 0)
        c->fitAll();
      else if (r.bounded(3) == 0)
        c->arrange();
      else
        c->setTransform(QTransform::fromScale(0.2 + r.bounded(2.0), 0.2 + r.bounded(2.0)));
      hub.options()->setStyle(OptionStyle(r.bounded(3)));
      break;
    }
    }
    QApplication::processEvents();
    const QString now = hub.workflow().text();
    if (now != last) {
      changes++;
      last = now;
      if (parseScript(now).text() != now || hub.workflow().rebuiltText() != now) {
        printf("the script is not kept:\n%s\n", qPrintable(now));
        failures++;
      }
    }
    while (hub.workflow().nodes().size() > 70) // keep it small
      hub.undoStack()->canUndo() ? hub.undo() : (void)hub.openScript(argv[1], &error);
    if (hub.workflow().nodes().isEmpty())
      hub.openScript(argv[1], &error);
    if (hub.isRunning()) {
      printf("something runs\n");
      failures++;
    }
  }
  closer.stop();
  printf("seed %s: %d actions, %d changes of the script, %d windows, %d menus, %d failures\n", argc > 2 ? argv[2] : "1", actions,
         changes, dialogs, menus, failures);
  return failures != 0;
}
