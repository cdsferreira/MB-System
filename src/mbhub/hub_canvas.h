/*--------------------------------------------------------------------
 *    The MB-system:  hub_canvas.h  26/12/2026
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
/* The drawing of a workflow: nodes, pins and wires, on Qt's graphics view. */
#ifndef HUB_CANVAS_H_
#define HUB_CANVAS_H_

#include <QElapsedTimer>
#include <QGraphicsView>
#include <QTimer>
#include <QVariantAnimation>
#include <QVector>

#include "hub_runner.h"
#include "hub_theme.h"
#include "hub_workflow.h"

namespace hub {

class GlowItem;
class NodeItem;
class WireItem;
class ZoneItem;

/* the sign for "out of date"; filled: it started here, hollow: follows from a step before */
void drawClock(QPainter *p, QPointF at, qreal radius, bool filled);

class Canvas : public QGraphicsView {
  Q_OBJECT
public:
  explicit Canvas(QWidget *parent = nullptr);
  ~Canvas() override;

  /* draws the workflow, which must stay alive; nodes without a position get one */
  void setWorkflow(Workflow *workflow);
  void arrange(); // place every node anew
  void fitAll();
  void showStart(); // all, or the first nodes at a readable size
  void selectNode(int node); // only this one; -1: none
  void pointAt(int node); // selects it and brings it into view
  void selectNodes(const QVector<int> &nodes);
  void setResult(int node, const NodeResult &result); // shown in the head of the node
  /* A folded zone is one box; what is right of it moves closer, and back when it is unfolded. */
  void setFolded(int zone, bool on);
  void setZonesRun(bool on); // whether their run buttons can be used now
  bool isShown(int node) const; // false: in a folded zone
  /* two bands cover each other, as after a change of the zones of a drawing made before */
  bool zonesOverlap() const;
  int selectedZone() const; // of all selected steps; -1: none or several
  /* parts of the band of a zone, in the scene */
  enum class ZonePart { None, Head, Fold, Run, RunOn };
  QPointF zonePoint(int zone, ZonePart part) const; // the middle

  int selectedNode() const; // -1 also if several are selected
  QVector<int> selectedNodes() const;
  /* moves the drawing when a step starts that is not in view; the size stays */
  void setFollowsRun(bool on);
  bool followsRun() const { return follow_; }
  void setFileWiresVisible(bool on);
  void setOrderWiresVisible(bool on); // off at first: the numbers of the steps tell the order
  /* the whole drawing, also without a window on the screen */
  QImage image(qreal scale = 2.0);

  /* the middle of a pin in the scene */
  QPointF pinPoint(int node, int pin, bool output) const;

signals:
  void nodeSelected(int node); // -1: none or several
  void nodeMoved();
  void pulsed(qreal strength); // 0 to 1, while a node runs
  /* a wire was drawn between two nodes; pin -1: dropped on the node, not on a pin */
  void connectRequested(int from, int from_pin, int to, int to_pin);
  /* a double click on the empty canvas, or a wire from an output that ends there (else from is -1) */
  void addRequested(QPointF at, int from, int from_pin);
  void deleteRequested();
  void menuRequested(QPoint global, QPointF at, int node, int wire); // wire: of Workflow::wires()
  void runZoneRequested(int zone, bool onward); // onward: and all steps after it
  void zoneMenuRequested(QPoint global, int zone);

protected:
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void mouseDoubleClickEvent(QMouseEvent *event) override;
  void contextMenuEvent(QContextMenuEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;
  bool viewportEvent(QEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void changeEvent(QEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

private:
  friend class NodeItem;
  friend class ZoneItem;
  struct Hit {
    int node = -1, pin = -1; // pin -1: on the node beside its pins
    bool output = false;
  };
  Hit hit(QPointF at) const;
  bool fits(const Hit &target) const; // for the wire that is drawn
  void endWire();
  int nextShown(int node, int by) const;
  int zoneAt(QPointF at, ZonePart *part) const; // -1: not on the head of a band
  void updateZones();
  void foldZones(); // shows or hides the nodes
  QRectF drawnRect() const; // what is shown
  void placeFree(int node);
  void nodeChangedPosition(int node);
  void zoom(qreal factor);
  void updateSceneRect();
  void updateHighlight();
  Work sourceOf(int node, const Pin &pin) const;
  void setRunning(int node); // -1: none
  void showRunning();
  void panTo(int node);

  Workflow *workflow_ = nullptr;
  QVector<NodeItem *> nodes_;
  QVector<WireItem *> wires_;
  QVector<ZoneItem *> zones_; // of Workflow::zones()
  bool zones_run_ = false;
  int held_zone_ = -1; // moved with the mouse
  QPointF held_at_;
  bool file_wires_ = true, order_wires_ = false;
  bool placing_ = false, follow_ = true;
  bool picking_ = false; // a click that only changes what is selected
  int running_ = -1;
  GlowItem *glow_ = nullptr; // around the running node, a child of it
  QTimer pulse_;
  QElapsedTimer pulse_time_;
  QVariantAnimation pan_;
  Hit start_; // of the wire that is drawn
  QGraphicsPathItem *drawn_ = nullptr;
};

} // namespace hub

#endif
