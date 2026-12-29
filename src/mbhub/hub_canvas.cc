/*--------------------------------------------------------------------
 *    The MB-system:  hub_canvas.cc  26/12/2026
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

#include "hub_canvas.h"
#include "hub_theme.h"

#include <cmath>

#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QGestureEvent>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QJsonArray>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QWheelEvent>

namespace hub {

namespace {

constexpr qreal kWidth = 270, kHeader = 46, kRow = 22, kFooter = 9, kPin = 5;
constexpr qreal kReadable = 0.7; // smallest scale with readable text
constexpr qreal kColumnGap = 110, kRowGap = 46;
/* the band of a zone: around its nodes, its head, and the box when it is folded */
constexpr qreal kZonePad = 34, kZoneHead = 84, kZoneWidth = 470, kZoneBox = 96, kZoneGap = 120;

QFont font(qreal size, bool bold = false, bool mono = false) {
  QFont f = mono ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QFont();
  f.setPixelSize(int(size));
  f.setBold(bold);
  return f;
}

} // namespace

void drawClock(QPainter *p, QPointF at, qreal radius, bool filled) {
  p->save();
  p->setRenderHint(QPainter::Antialiasing);
  p->setPen(QPen(Qt::white, radius * 0.16));
  p->setBrush(theme::kOutdated);
  p->drawEllipse(at, radius, radius);
  if (!filled) {
    p->setPen(Qt::NoPen);
    p->setBrush(Qt::white);
    p->drawEllipse(at, radius * 0.74, radius * 0.74);
  }
  p->setPen(QPen(QColor(60, 40, 0), radius * 0.17, Qt::SolidLine, Qt::RoundCap));
  p->drawLine(at, at - QPointF(0, radius * 0.46));
  p->drawLine(at, at + QPointF(radius * 0.34, radius * 0.16));
  p->restore();
}

/*--------------------------------------------------------------------*/

/* the light around a running or selected node; it takes no clicks */
class GlowItem : public QGraphicsItem {
public:
  GlowItem(QGraphicsItem *node, qreal height) : QGraphicsItem(node), height_(height) {
    setFlag(ItemStacksBehindParent);
    setAcceptedMouseButtons(Qt::NoButton);
  }
  void setStrength(qreal strength) { // 0 to 1
    strength_ = strength;
    update();
  }
  QRectF boundingRect() const override { return QRectF(0, 0, kWidth, height_).adjusted(-kGlow, -kGlow, kGlow, kGlow); }
  QPainterPath shape() const override { return {}; }
  void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override {
    /* wide enough to be seen in a small drawing as well */
    const qreal scale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform()) / p->device()->devicePixelRatioF();
    const qreal width = qBound(qreal(16), 9 / qMax(scale, qreal(0.01)), kGlow);
    QColor c(33, 150, 243);
    c.setAlphaF(float(0.05 + 0.13 * strength_));
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    p->setBrush(c);
    for (int i = 1; i <= 6; i++) { // one over the other: bright at the node, faint outside
      const qreal d = width * i / 6;
      p->drawRoundedRect(QRectF(0, 0, kWidth, height_).adjusted(-d, -d, d, d), 7 + d, 7 + d);
    }
  }

private:
  static constexpr qreal kGlow = 40;
  qreal height_, strength_ = 0.5;
};

/*--------------------------------------------------------------------*/

class NodeItem : public QGraphicsItem {
public:
  NodeItem(Canvas *canvas, const Workflow *workflow, int index) : canvas_(canvas), workflow_(workflow), index_(index) {
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setZValue(2);
    const Node &n = node();
    /* a row for each file shown; what is read through a datalist goes to the row of the datalist */
    int rows = 0;
    for (const Pin &p : n.inputs)
      input_rows_ << (p.shown() ? rows++ : qMax(0, rows - 1));
    for (const Pin &p : n.outputs)
      output_rows_ << (p.shown() ? rows++ : qMax(0, rows - 1));
    /* without files the text of the step says more than an empty box */
    if (rows == 0) {
      text_ = workflow_->script().statements[n.statement].text.simplified();
      rows = 1;
    }
    height_ = kHeader + kFooter + kRow * rows;
    selected_ = new GlowItem(this, height_);
    selected_->setStrength(1);
    selected_->hide();
    setToolTip(workflow_->script().statements[n.statement].text);
  }

  void setResult(const NodeResult &result) {
    result_ = result;
    showSelected();
    setToolTip(workflow_->script().statements[node().statement].text + (result.message.isEmpty() ? "" : "\n\n" + result.message));
    update();
  }

  void setRunningTime(qint64 milliseconds) {
    if (milliseconds / 1000 == result_.milliseconds / 1000)
      return;
    result_.milliseconds = milliseconds;
    update();
  }

  const Node &node() const { return workflow_->nodes()[index_]; }
  int index() const { return index_; }
  qreal height() const { return height_; }
  QRectF boundingRect() const override { return QRectF(-kClock - 2, -kClock - 2, kWidth + kClock + kPin + 4, height_ + kClock + kPin + 6); }

  QPainterPath shape() const override { // what the mouse takes: not the room for the clock
    QPainterPath p;
    p.addRect(QRectF(0, 0, kWidth, height_).adjusted(-kPin, -kPin, kPin, kPin));
    return p;
  }

  /* in a folded zone the lines go to its box */
  void setFold(const QRectF &box) { fold_ = box; }
  bool isFolded() const { return !fold_.isNull(); }
  const NodeResult &result() const { return result_; }

  QPointF inputPoint(int pin) const { // -1: the running order
    if (!fold_.isNull())
      return QPointF(fold_.left(), pin < 0 ? fold_.bottom() - 25 : fold_.center().y());
    return pos() + (pin < 0 ? QPointF(kWidth / 2, 0) : QPointF(0, rowY(input_rows_[pin])));
  }
  QPointF outputPoint(int pin) const {
    if (!fold_.isNull())
      return QPointF(fold_.right(), pin < 0 ? fold_.bottom() - 25 : fold_.center().y());
    return pos() + (pin < 0 ? QPointF(kWidth / 2, height_) : QPointF(kWidth, rowY(output_rows_[pin])));
  }

  /* the pin within this distance; -1: none */
  int pinAt(QPointF at, qreal distance, bool *output) const {
    const Node &n = node();
    if (!isVisible())
      return -1;
    for (int i = 0; i < n.inputs.size(); i++)
      if (n.inputs[i].shown() && QLineF(at, inputPoint(i)).length() <= distance) {
        *output = false;
        return i;
      }
    for (int i = 0; i < n.outputs.size(); i++)
      if (n.outputs[i].shown() && QLineF(at, outputPoint(i)).length() <= distance) {
        *output = true;
        return i;
      }
    return -1;
  }

  void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override {
    const Node &n = node();
    const Work work = workOf(n);
    const QRectF box(0, 0, kWidth, height_);
    if (n.off)
      p->setOpacity(0.5);
    const QColor head = n.off ? theme::header(Work::Other) : theme::header(work), on_head = n.off ? QColor(Qt::white) : theme::onHeader(work);
    p->setRenderHint(QPainter::Antialiasing);
    QPainterPath outline;
    outline.addRoundedRect(box, 7, 7);
    p->fillPath(outline, theme::kBody);
    p->save();
    p->setClipPath(outline);
    p->fillRect(QRectF(0, 0, kWidth, kHeader), head);
    p->restore();

    p->setPen(on_head);
    const qreal left = !isOutdated() ? 10 : result_.follows ? 14 : 21; // beside the clock
    drawText(p, QRectF(left, 5, kWidth - 36 - left, 20), n.title, font(14, true), Qt::ElideRight);
    const QString state = stateText();
    const QFontMetricsF m(font(12, true), p->device());
    const qreal state_width = state.isEmpty() ? 0 : m.horizontalAdvance(state) + 14;
    drawText(p, QRectF(10, 24, kWidth - 24 - state_width, 17), n.kind == NodeKind::Shell ? "bash" : n.command,
             font(12, false, true), Qt::ElideRight);
    if (!state.isEmpty()) {
      const QRectF badge(kWidth - 8 - state_width, 24, state_width, 17);
      p->setPen(Qt::NoPen);
      p->setBrush(isOutdated() && !result_.follows ? QColor(255, 180, 40) : QColor(255, 255, 255, 235));
      p->drawRoundedRect(badge, 8, 8);
      p->setPen(isOutdated() && !result_.follows ? QColor(60, 40, 0) : stateColor());
      drawText(p, badge, state, font(12, true), Qt::ElideNone, Qt::AlignHCenter);
      p->setPen(on_head);
    }
    p->setFont(font(12));
    p->drawText(QRectF(kWidth - 36, 5, 28, 20), Qt::AlignRight | Qt::AlignVCenter, QString::number(index_ + 1));

    p->setPen(theme::kText);
    if (!text_.isEmpty())
      drawText(p, QRectF(10, kHeader + 4, kWidth - 20, kRow), text_, font(11, false, true), Qt::ElideRight);
    for (int i = 0; i < n.inputs.size(); i++)
      if (n.inputs[i].shown())
        drawPin(p, n.inputs[i], QPointF(0, rowY(input_rows_[i])), false);
    for (int i = 0; i < n.outputs.size(); i++)
      if (n.outputs[i].shown())
        drawPin(p, n.outputs[i], QPointF(kWidth, rowY(output_rows_[i])), true);

    p->setBrush(Qt::NoBrush);
    const bool marked = result_.state == NodeState::Running || result_.state == NodeState::Failed || isOutdated();
    p->setPen(QPen(isSelected()                             ? theme::kSelected
                   : isOutdated()                           ? theme::kOutdated
                   : result_.state == NodeState::Running    ? theme::kRunning
                   : result_.state == NodeState::Failed     ? theme::kFailed
                                                            : theme::kFrame,
                   isOutdated() ? (result_.follows ? 2 : 4.5) : isSelected() || marked ? 3 : 1.5));
    p->drawPath(outline);
    /* running order: in at the top, out at the bottom */
    p->setPen(Qt::NoPen);
    p->setBrush(theme::kOrder);
    for (const qreal y : canvas_->order_wires_ ? QVector<qreal>{0, height_} : QVector<qreal>())
      p->drawPolygon(QPolygonF({QPointF(kWidth / 2 - 6, y - 3), QPointF(kWidth / 2 + 6, y - 3), QPointF(kWidth / 2, y + 5)}));
    /* larger in a small drawing, where the words cannot be read */
    if (isOutdated()) {
      const qreal scale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform()) / p->device()->devicePixelRatioF();
      drawClock(p, QPointF(0, 0), result_.follows ? qBound(qreal(11), 6 / qMax(scale, qreal(0.01)), kClock * 2 / 3) : qBound(qreal(17), 10 / qMax(scale, qreal(0.01)), kClock), !result_.follows);
    }
  }

protected:
  QVariant itemChange(GraphicsItemChange change, const QVariant &value) override {
    if (change == ItemPositionHasChanged)
      canvas_->nodeChangedPosition(index_);
    if (change == ItemSelectedHasChanged)
      showSelected();
    return QGraphicsItem::itemChange(change, value);
  }

private:
  /* the running node has its own light, which pulses */
  void showSelected() { selected_->setVisible(isSelected() && result_.state != NodeState::Running); }
  bool isOutdated() const { return result_.state == NodeState::Outdated && !node().off; }
  qreal rowY(int row) const { return kHeader + 4 + kRow * (0.5 + row); }

  static QString longTime(qint64 s) {
    return s < 60     ? QString("%1 s").arg(s)
           : s < 3600 ? QString("%1 min %2 s").arg(s / 60).arg(s % 60)
                      : QString("%1 h %2 min").arg(s / 3600).arg(s / 60 % 60);
  }

  /* a sign and a word, not only a colour */
  QString stateText() const {
    if (node().off)
      return "off";
    const qint64 s = (result_.milliseconds + 500) / 1000;
    const QString time = result_.milliseconds < 9950 ? QString::number(double(result_.milliseconds) / 1000, 'f', 1) + " s"
                         : longTime(s);
    switch (result_.state) {
    case NodeState::None: return {};
    case NodeState::Waiting: return "waiting";
    case NodeState::Running: return QString::fromUtf8("\u25B6 running ") + longTime(result_.milliseconds / 1000);
    case NodeState::Done: return QString::fromUtf8("\u2713 ") + time;
    case NodeState::Warning: return QString::fromUtf8("! check");
    case NodeState::Failed: return QString::fromUtf8("\u2717 error") + (result_.exit_code ? QString(" %1").arg(result_.exit_code) : QString());
    case NodeState::Stopped: return QString::fromUtf8("\u25A0 stopped");
    case NodeState::Outdated: return "out of date";
    }
    return {};
  }
  QColor stateColor() const {
    if (node().off)
      return QColor(80, 80, 80);
    switch (result_.state) {
    case NodeState::Running: return QColor(21, 101, 192);
    case NodeState::Done: return QColor(27, 115, 40);
    case NodeState::Failed: return QColor(198, 40, 40);
    case NodeState::Warning:
    case NodeState::Outdated: return QColor(170, 85, 0);
    default: return QColor(80, 80, 80);
    }
  }

  static void drawText(QPainter *p, const QRectF &r, const QString &text, const QFont &f, Qt::TextElideMode mode,
                       Qt::Alignment align = Qt::AlignLeft) {
    p->setFont(f);
    p->drawText(r, int(align) | Qt::AlignVCenter, QFontMetricsF(f, p->device()).elidedText(text, mode, r.width()));
  }

  void drawPin(QPainter *p, const Pin &pin, QPointF at, bool output) const {
    /* an input has the colour of the step that makes the file, as the line to it */
    const QColor c = theme::line(output ? workOf(node()) : canvas_->sourceOf(index_, pin));
    p->setPen(QPen(c, 2));
    /* hollow: no described node before it makes this file */
    p->setBrush(output || pin.linked ? QBrush(c) : QBrush(theme::kBody));
    p->drawEllipse(at, kPin, kPin);
    QFont f = font(12);
    const bool unset = pin.file.isEmpty();
    f.setItalic(pin.is_default || unset);
    p->setPen(unset ? theme::kFaint : theme::kText);
    drawText(p, QRectF(12, at.y() - kRow / 2, kWidth - 24, kRow),
             unset ? pin.name + " (not set)" : pin.file + (pin.is_default ? " (default)" : ""), f,
             Qt::ElideMiddle, output ? Qt::AlignRight : Qt::AlignLeft);
  }

  Canvas *canvas_;
  const Workflow *workflow_;
  int index_;
  qreal height_ = 0;
  QVector<int> input_rows_, output_rows_;
  QString text_;
  NodeResult result_;
  QRectF fold_;
  static constexpr qreal kClock = 36; // largest radius
  GlowItem *selected_; // a child
};

/*--------------------------------------------------------------------*/

class WireItem : public QGraphicsPathItem {
public:
  WireItem(const Wire &wire, const NodeItem *from, const NodeItem *to) : wire_(wire), from_(from), to_(to) {
    setZValue(wire.isOrder() ? 0 : 1);
    setHighlighted(false, false);
    updatePath();
  }

  const Wire &wire() const { return wire_; }
  /* not inside of a folded zone */
  void show(bool on) { setVisible(on && (from_->isVisible() || to_->isVisible() || from_->outputPoint(-1) != to_->outputPoint(-1))); }

  QPainterPath shape() const override { // the line, not the area that it encloses
    QPainterPathStroker s;
    s.setWidth(12);
    return s.createStroke(path());
  }

  void updatePath() {
    const QPointF a = from_->outputPoint(wire_.from_pin), b = to_->inputPoint(wire_.to_pin);
    QPainterPath path(a);
    if (wire_.isOrder() && !from_->isFolded() && !to_->isFolded()) {
      const qreal d = b.y() > a.y() && std::abs(a.x() - b.x()) < 5 ? (b.y() - a.y()) / 2 : 45;
      if (b.y() > a.y() + 20)
        path.cubicTo(a + QPointF(0, qMax(d, (b.y() - a.y()) / 2)), b - QPointF(0, qMax(d, (b.y() - a.y()) / 2)), b);
      else { // back to the top of a further column, through the gap between the columns
        const qreal side = b.x() > a.x() ? 1 : -1;
        const QPointF m((b.x() - side * (kWidth + kColumnGap) / 2), (a.y() + b.y()) / 2);
        path.cubicTo(a + QPointF(0, 40), QPointF(m.x(), a.y() + 40), QPointF(m.x(), a.y() - 20));
        path.lineTo(QPointF(m.x(), b.y() + 20));
        path.cubicTo(QPointF(m.x(), b.y() - 40), b - QPointF(0, 40), b);
      }
    }
    else {
      const qreal d = qMax(qreal(40), std::abs(b.x() - a.x()) / 2);
      path.cubicTo(a + QPointF(d, 0), b - QPointF(d, 0), b);
    }
    setPath(path);
  }

  void setHighlighted(bool on, bool others) {
    QColor c = wire_.isOrder() ? theme::kOrder : theme::line(workOf(from_->node()));
    if (others && !on)
      c.setAlpha(120);
    setPen(QPen(c, on ? 3.5 : 2, wire_.isOrder() ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
  }

private:
  Wire wire_;
  const NodeItem *from_, *to_;
};

/*--------------------------------------------------------------------*/

/* The band of a zone behind its nodes, or its box when it is folded. The canvas takes the clicks. */
class ZoneItem : public QGraphicsItem {
public:
  ZoneItem(const Canvas *canvas, const Workflow *workflow, int index) : canvas_(canvas), workflow_(workflow), index_(index) {
    setZValue(-1);
    setAcceptedMouseButtons(Qt::NoButton);
  }

  const Zone &zone() const { return workflow_->zones()[index_]; }
  /* around the nodes, also if they are hidden */
  QRectF full() const {
    QRectF r;
    for (int i = zone().first; i <= zone().last; i++)
      r |= QRectF(canvas_->nodes_[i]->pos(), QSizeF(kWidth, canvas_->nodes_[i]->height()));
    r.adjust(-kZonePad, -kZonePad - kZoneHead, kZonePad, kZonePad);
    r.setWidth(qMax(r.width(), kZoneWidth));
    return r;
  }
  QRectF band() const { return zone().folded ? QRectF(full().topLeft(), QSizeF(kZoneWidth, kZoneHead + kZoneBox)) : full(); }
  QRectF part(Canvas::ZonePart part) const {
    const QRectF b = band();
    switch (part) {
    case Canvas::ZonePart::Head: return QRectF(b.topLeft(), QSizeF(b.width(), zone().folded ? b.height() : kZoneHead));
    case Canvas::ZonePart::Fold: return QRectF(b.left() + 8, b.top() + 12, 56, 60);
    case Canvas::ZonePart::Run: return QRectF(b.right() - 136, b.top() + 12, 60, 60);
    case Canvas::ZonePart::RunOn: return QRectF(b.right() - 70, b.top() + 12, 60, 60);
    case Canvas::ZonePart::None: break;
    }
    return {};
  }
  Canvas::ZonePart partAt(QPointF at) const {
    for (Canvas::ZonePart p : {Canvas::ZonePart::Fold, Canvas::ZonePart::Run, Canvas::ZonePart::RunOn, Canvas::ZonePart::Head})
      if (part(p).contains(at))
        return p;
    return Canvas::ZonePart::None;
  }

  void refresh() {
    const QRectF now = band();
    if (now != band_) {
      prepareGeometryChange();
      band_ = now;
    }
    setZValue(zone().folded ? 1.5 : -1); // lines to other zones pass behind the box
    state();
    setToolTip(QString("%1: steps %2 to %3%4\n\nTriangle: fold or unfold. Arrow: run this zone.\nTwo arrows: run it and all steps after it. Right button: more.\nDrag it here to move the zone.")
                   .arg(zone().name).arg(zone().first + 1).arg(zone().last + 1).arg(text_.isEmpty() ? QString() : ", " + text_));
    update();
  }

  QRectF boundingRect() const override { return band_.adjusted(-4, -4, 4, 4); }
  QPainterPath shape() const override { // for the tool tip
    QPainterPath p;
    p.addRect(part(Canvas::ZonePart::Head));
    return p;
  }

  void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override {
    const qreal scale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform()) / p->device()->devicePixelRatioF();
    p->setRenderHint(QPainter::Antialiasing);
    QPainterPath outline;
    outline.addRoundedRect(band_, 16, 16);
    p->fillPath(outline, theme::kZone);
    p->save();
    p->setClipPath(outline);
    p->fillRect(QRectF(band_.topLeft(), QSizeF(band_.width(), kZoneHead)), theme::kZoneHead);
    p->restore();
    p->setPen(QPen(border_, border_ == theme::kFrame ? 2 : 5));
    p->setBrush(Qt::NoBrush);
    p->drawPath(outline);

    /* the triangle, as in a list */
    const QPointF c = part(Canvas::ZonePart::Fold).center();
    p->setPen(Qt::NoPen);
    p->setBrush(theme::kText);
    p->drawPolygon(zone().folded ? QPolygonF({c + QPointF(-8, -14), c + QPointF(13, 0), c + QPointF(-8, 14)})
                                 : QPolygonF({c + QPointF(-14, -8), c + QPointF(14, -8), c + QPointF(0, 13)}));
    for (Canvas::ZonePart b : {Canvas::ZonePart::Run, Canvas::ZonePart::RunOn}) {
      const QRectF r = part(b);
      p->setOpacity(canvas_->zones_run_ ? 1 : 0.35);
      p->setBrush(theme::kBody);
      p->setPen(QPen(theme::kFrame, 2));
      p->drawRoundedRect(r, 10, 10);
      p->setPen(Qt::NoPen);
      p->setBrush(theme::kRunButton);
      const int arrows = b == Canvas::ZonePart::Run ? 1 : 2;
      for (int k = 0; k < arrows; k++) {
        const QPointF a = r.center() + QPointF(arrows == 1 ? -9 : -20 + 20 * k, 0);
        const qreal h = arrows == 1 ? 16 : 13, w = arrows == 1 ? 25 : 20;
        p->drawPolygon(QPolygonF({a + QPointF(0, -h), a + QPointF(w, 0), a + QPointF(0, h)}));
      }
      p->setOpacity(1);
    }

    /* the name is larger in a small drawing; then the state takes the place of the numbers of the steps */
    const QRectF words(band_.left() + 68, band_.top() + 6, band_.width() - 68 - 146, kZoneHead - 12);
    const qreal size = 15 / qMax(scale, qreal(0.01));
    p->setPen(theme::kText);
    const bool small = size > 34;
    drawWords(p, small ? words : QRectF(words.topLeft(), QSizeF(words.width(), 40)), zone().name, 24, qMin(size, qreal(56)), true);
    if (zone().folded) {
      const QRectF box(band_.left() + 24, band_.top() + kZoneHead + 8, band_.width() - 48, kZoneBox - 16);
      p->setPen(theme::kFaint);
      const int steps = zone().last - zone().first + 1;
      if (small && border_ != theme::kFrame)
        p->setPen(border_);
      drawWords(p, box, small ? text_ : steps == 1 ? QString("1 step") : QString("%1 steps, %2 to %3").arg(steps).arg(zone().first + 1).arg(zone().last + 1), 22, qMin(size, qreal(48)));
    }
    if (!small) {
      p->setPen(border_ == theme::kFrame ? theme::kFaint : border_);
      drawWords(p, QRectF(words.left(), words.top() + 40, words.width(), 30), text_, 18, 18, true);
    }
    if (outdated_)
      drawClock(p, band_.topLeft(), qBound(qreal(22), 11 / qMax(scale, qreal(0.01)), qreal(30)), true);
  }

private:
  /* as large as wanted if it fits, but not below the smallest size */
  static void drawWords(QPainter *p, const QRectF &r, const QString &text, qreal smallest, qreal wanted, bool bold = false) {
    QFont f = font(qMax(smallest, wanted), bold);
    const qreal width = QFontMetricsF(f, p->device()).horizontalAdvance(text);
    if (width > r.width())
      f = font(qMax(smallest, f.pixelSize() * r.width() / width), bold);
    p->setFont(f);
    p->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(f, p->device()).elidedText(text, Qt::ElideRight, r.width()));
  }

  /* of the zone as a whole, from its steps */
  void state() {
    int steps = 0, done = 0, running = -1, failed = -1, check = 0, outdated = 0, waiting = 0, stopped = 0;
    for (int i = zone().first; i <= zone().last; i++) {
      if (canvas_->nodes_[i]->node().off)
        continue;
      steps++;
      switch (canvas_->nodes_[i]->result().state) {
      case NodeState::None: break;
      case NodeState::Waiting: waiting++; break;
      case NodeState::Running: running = i; break;
      case NodeState::Failed: failed = failed < 0 ? i : failed; break;
      case NodeState::Stopped: stopped++; break;
      case NodeState::Outdated: outdated++; break;
      case NodeState::Warning: check++; done++; break;
      case NodeState::Done: done++; break;
      }
    }
    outdated_ = false;
    border_ = theme::kFrame;
    if (steps == 0)
      text_ = "switched off";
    else if (running >= 0) {
      text_ = QString::fromUtf8("\u25B6 step %1, %2 of %3 done").arg(running + 1).arg(done).arg(steps);
      border_ = theme::kRunning;
    }
    else if (failed >= 0) {
      text_ = QString::fromUtf8("\u2717 error in step %1").arg(failed + 1);
      border_ = theme::kFailed;
    }
    else if (waiting > 0)
      text_ = "waiting";
    else if (outdated > 0) {
      text_ = QString("out of date: %1 of %2 steps").arg(outdated).arg(steps);
      border_ = theme::kOutdated;
      outdated_ = true;
    }
    else if (stopped > 0)
      text_ = QString::fromUtf8("\u25A0 stopped, %1 of %2 done").arg(done).arg(steps);
    else if (done == 0)
      text_ = "not run";
    else if (done < steps)
      text_ = QString("%1 of %2 steps done").arg(done).arg(steps);
    else
      text_ = check ? QString::fromUtf8("\u2713 done, %1 to check").arg(check) : QString::fromUtf8("\u2713 up to date");
  }

  const Canvas *canvas_;
  const Workflow *workflow_;
  int index_;
  QRectF band_;
  QString text_;
  QColor border_ = theme::kFrame;
  bool outdated_ = false;
};

/*--------------------------------------------------------------------*/

Canvas::Canvas(QWidget *parent) : QGraphicsView(parent) {
  setScene(new QGraphicsScene(this));
  setRenderHint(QPainter::Antialiasing);
  setDragMode(ScrollHandDrag);
  setTransformationAnchor(AnchorUnderMouse);
  setViewportUpdateMode(BoundingRectViewportUpdate);
  setBackgroundBrush(theme::kBackground);
  setAccessibleName("Workflow");
  connect(&pulse_, &QTimer::timeout, this, [this] { // one slow breath in 2.2 s
    const qreal strength = 0.5 + 0.5 * std::cos(double(pulse_time_.elapsed()) / 2200 * 2 * 3.14159265);
    glow_->setStrength(strength);
    nodes_[running_]->setRunningTime(pulse_time_.elapsed());
    emit pulsed(strength);
  });
  pan_.setDuration(450);
  pan_.setEasingCurve(QEasingCurve::InOutQuad);
  connect(&pan_, &QVariantAnimation::valueChanged, this, [this](const QVariant &at) { centerOn(at.toPointF()); });
  connect(scene(), &QGraphicsScene::selectionChanged, this, [this] {
    updateHighlight();
    emit nodeSelected(selectedNode());
  });
}

/* The scene reports each selected node it deletes; without this, updateHighlight()
 * would then look at nodes that are already gone. */
Canvas::~Canvas() { setWorkflow(nullptr); }

void Canvas::setWorkflow(Workflow *workflow) {
  setRunning(-1);
  pan_.stop();
  {
    const QSignalBlocker quiet(scene());
    scene()->clear();
  }
  nodes_.clear();
  wires_.clear();
  zones_.clear();
  held_zone_ = -1;
  drawn_ = nullptr;
  workflow_ = workflow;
  if (!workflow_)
    return;
  placing_ = true;
  for (int i = 0; i < workflow_->nodes().size(); i++) {
    nodes_ << new NodeItem(this, workflow_, i);
    scene()->addItem(nodes_.last());
  }
  for (int i = 0; i < workflow_->zones().size(); i++) // null: no steps, nothing to draw
    if (workflow_->zones()[i].isEmpty())
      zones_ << nullptr;
    else {
      zones_ << new ZoneItem(this, workflow_, i);
      scene()->addItem(zones_.last());
    }
  bool all = true;
  for (NodeItem *n : nodes_)
    all = all && n->node().placed;
  if (!all) {
    QVector<QPointF> kept;
    QVector<bool> had;
    for (NodeItem *n : nodes_) {
      kept << n->node().position;
      had << n->node().placed;
    }
    arrange();
    placing_ = true;
    for (int i = 0; i < nodes_.size(); i++)
      if (had[i])
        nodes_[i]->setPos(kept[i]);
    for (int i = 0; i < nodes_.size(); i++)
      if (had[i])
        workflow_->setPosition(i, kept[i]);
      else if (had.contains(true))
        placeFree(i);
  }
  for (NodeItem *n : nodes_)
    n->setPos(n->node().position);
  for (const Wire &w : workflow_->wires()) {
    wires_ << new WireItem(w, nodes_[w.from], nodes_[w.to]);
    scene()->addItem(wires_.last());
  }
  placing_ = false;
  foldZones();
  updateSceneRect();
}

/* right of the node whose file it reads, else below the one before it, where there is room */
void Canvas::placeFree(int node) {
  NodeItem *n = nodes_[node];
  QPointF at = node > 0 ? nodes_[node - 1]->pos() + QPointF(0, nodes_[node - 1]->height() + kRowGap)
                        : nodes_.value(1) ? nodes_[1]->pos() - QPointF(0, n->height() + kRowGap) : QPointF();
  for (const Wire &w : workflow_->wires())
    if (!w.isOrder() && w.to == node && workflow_->zoneOf(w.from) == workflow_->zoneOf(node))
      at = nodes_[w.from]->pos() + QPointF(kWidth + kColumnGap, 0);
  bool room = false;
  while (!room) {
    room = true;
    for (int i = 0; i < nodes_.size(); i++)
      if (i != node && QRectF(at, QSizeF(kWidth, n->height() + 15)).intersects(QRectF(nodes_[i]->pos(), QSizeF(kWidth, nodes_[i]->height() + 15)))) {
        at.setY(nodes_[i]->pos().y() + nodes_[i]->height() + kRowGap);
        room = false;
      }
  }
  workflow_->setPosition(node, at);
  n->setPos(at);
}

/* Columns by the files that link the nodes, in each column the running order from the top. The
 * zones stand side by side, each with columns of its own. */
void Canvas::arrange() {
  if (!workflow_)
    return;
  placing_ = true;
  QVector<int> column(nodes_.size(), 0);
  const QVector<Zone> &zones = workflow_->zones();
  for (int i = 0; i < nodes_.size(); i++) // a wire comes from a step before
    for (const Wire &w : workflow_->wires())
      if (zones.isEmpty())
        column[i] = nodes_[i]->node().column;
      else if (!w.isOrder() && w.to == i && workflow_->zoneOf(w.from) == workflow_->zoneOf(i))
        column[i] = qMax(column[i], column[w.from] + 1);
  qreal left = 0;
  for (int first = 0, last = 0; first < nodes_.size(); first = last + 1) {
    const int z = workflow_->zoneOf(first); // -1: steps outside of the zones
    for (last = first; last + 1 < nodes_.size() && workflow_->zoneOf(last + 1) == z;)
      last++;
    if (z >= 0)
      left += kZonePad; // the band begins left of its nodes
    QHash<int, qreal> next_y;
    qreal width = 0;
    for (int i = first; i <= last; i++) {
      const QPointF at(left + column[i] * (kWidth + kColumnGap), next_y.value(column[i], 0));
      next_y[column[i]] = at.y() + nodes_[i]->height() + kRowGap;
      width = qMax(width, at.x() - left + kWidth);
      workflow_->setPosition(i, at);
      nodes_[i]->setPos(at);
    }
    left += (z < 0 ? width : zones[z].folded ? kZoneWidth : qMax(width + 2 * kZonePad, kZoneWidth)) + kZoneGap - (z < 0 ? 0 : kZonePad);
  }
  placing_ = false;
  foldZones();
  updateSceneRect();
}

bool Canvas::isShown(int node) const { return nodes_[node]->isVisible(); }

/* the place of the bands after nodes moved */
void Canvas::updateZones() {
  for (ZoneItem *z : zones_)
    if (z)
      z->refresh();
}

void Canvas::foldZones() {
  updateZones();
  for (NodeItem *n : nodes_) {
    const int z = workflow_->zoneOf(n->index());
    const bool folded = z >= 0 && workflow_->zones()[z].folded;
    n->setFold(folded ? zones_[z]->band() : QRectF());
    n->setVisible(!folded);
  }
  for (WireItem *w : wires_) {
    w->updatePath();
    w->show(w->wire().isOrder() ? order_wires_ : file_wires_);
  }
}

void Canvas::setFolded(int zone, bool on) {
  if (!workflow_ || zone < 0 || zone >= zones_.size() || !zones_[zone] || workflow_->zones()[zone].folded == on)
    return;
  /* what stands right of the band or the box, zones as a whole */
  const QRectF full = zones_[zone]->full();
  const qreal right = on ? full.right() : full.left() + kZoneWidth, by = (full.width() - kZoneWidth) * (on ? -1 : 1);
  QVector<int> move;
  for (int i = 0; i < nodes_.size(); i++) {
    const int z = workflow_->zoneOf(i);
    if (z != zone && (z >= 0 ? zones_[z]->band().left() : nodes_[i]->pos().x()) >= right)
      move << i;
  }
  placing_ = true;
  for (int i : move) {
    nodes_[i]->setPos(nodes_[i]->pos() + QPointF(by, 0));
    workflow_->setPosition(i, nodes_[i]->pos());
  }
  placing_ = false;
  workflow_->setFolded(zone, on);
  foldZones();
  updateSceneRect();
  emit nodeMoved();
}

bool Canvas::zonesOverlap() const {
  for (int a = 0; a < zones_.size(); a++) {
    if (!zones_[a])
      continue;
    const QRectF band = zones_[a]->band();
    for (int b = a + 1; b < zones_.size(); b++)
      if (zones_[b] && zones_[b]->band().intersects(band))
        return true;
    for (int i = 0; i < nodes_.size(); i++)
      if (workflow_->zoneOf(i) < 0 && band.intersects(QRectF(nodes_[i]->pos(), QSizeF(kWidth, nodes_[i]->height()))))
        return true;
  }
  return false;
}

int Canvas::selectedZone() const {
  const QVector<int> s = selectedNodes();
  if (s.isEmpty() || workflow_->zoneOf(s.first()) != workflow_->zoneOf(s.last()))
    return -1; // zones are consecutive steps
  return workflow_->zoneOf(s.first());
}

int Canvas::zoneAt(QPointF at, ZonePart *part) const {
  for (int i = 0; i < zones_.size(); i++)
    if (zones_[i] && (*part = zones_[i]->partAt(at)) != ZonePart::None)
      return i;
  *part = ZonePart::None;
  return -1;
}

QPointF Canvas::zonePoint(int zone, ZonePart part) const { return zones_[zone]->part(part).center(); }

void Canvas::setZonesRun(bool on) {
  if (on == zones_run_)
    return;
  zones_run_ = on;
  updateZones();
}

void Canvas::nodeChangedPosition(int node) {
  if (placing_ || !workflow_)
    return;
  workflow_->setPosition(node, nodes_[node]->pos());
  for (WireItem *w : wires_)
    if (w->wire().from == node || w->wire().to == node)
      w->updatePath();
  if (const int zone = workflow_->zoneOf(node); zone >= 0)
    zones_[zone]->refresh();
  /* Not while the mouse holds the node: another area scrolls the view, for which Qt repeats the
   * mouse move, which moves the node again, without end. mouseReleaseEvent() does it. */
  if (!scene()->mouseGrabberItem())
    updateSceneRect();
  emit nodeMoved();
}

void Canvas::updateSceneRect() { setSceneRect(drawnRect().adjusted(-200, -200, 200, 200)); }

QRectF Canvas::drawnRect() const {
  QRectF r;
  for (const QGraphicsItem *i : scene()->items())
    if (i->isVisible() && !i->parentItem()) // with the light around a node also when it is off: the size stays
      r |= i->mapRectToScene(i->boundingRect() | i->childrenBoundingRect());
  return r;
}

void Canvas::fitAll() {
  pan_.stop();
  if (nodes_.isEmpty())
    return;
  fitInView(drawnRect().adjusted(-20, -20, 20, 20), Qt::KeepAspectRatio);
  if (transform().m11() > 1.2)
    setTransform(QTransform::fromScale(1.2, 1.2));
}

void Canvas::showStart() {
  fitAll();
  if (nodes_.isEmpty() || transform().m11() >= kReadable)
    return;
  setTransform(QTransform::fromScale(kReadable, kReadable));
  const QRectF all = drawnRect();
  const QSizeF seen = QSizeF(viewport()->size()) / kReadable;
  centerOn(all.left() - 20 + seen.width() / 2, all.top() - 20 + qMin(seen.height(), all.height() + 40) / 2);
}

void Canvas::selectNode(int node) {
  if (node == selectedNode() && (node >= 0 || selectedNodes().isEmpty()))
    return;
  scene()->clearSelection();
  if (node >= 0 && node < nodes_.size()) {
    setFolded(workflow_->zoneOf(node), false);
    nodes_[node]->setSelected(true);
    ensureVisible(nodes_[node]);
  }
}

void Canvas::selectNodes(const QVector<int> &nodes) {
  if (nodes == selectedNodes())
    return;
  for (int i : nodes)
    setFolded(workflow_->zoneOf(i), false);
  {
    const QSignalBlocker quiet(scene()); // one report at the end
    for (NodeItem *n : nodes_)
      n->setSelected(nodes.contains(n->index()));
  }
  updateHighlight();
  emit nodeSelected(selectedNode());
}

void Canvas::setResult(int node, const NodeResult &result) {
  if (node < 0 || node >= nodes_.size())
    return;
  nodes_[node]->setResult(result);
  if (const int zone = workflow_->zoneOf(node); zone >= 0)
    zones_[zone]->refresh();
  if (result.state == NodeState::Running)
    setRunning(node);
  else if (node == running_)
    setRunning(-1);
}

void Canvas::setRunning(int node) {
  if (node == running_)
    return;
  delete glow_;
  glow_ = nullptr;
  running_ = node;
  if (node < 0) {
    pulse_.stop();
    return;
  }
  glow_ = new GlowItem(nodes_[node], nodes_[node]->height());
  pulse_time_.start();
  pulse_.start(50);
  showRunning();
}

void Canvas::setFollowsRun(bool on) {
  follow_ = on;
  if (on)
    showRunning();
  else
    pan_.stop();
}

void Canvas::showRunning() {
  if (!follow_ || running_ < 0 || scene()->mouseGrabberItem() || drawn_)
    return;
  panTo(running_);
}

/* moves the drawing if the node is not in view */
void Canvas::panTo(int index) {
  const NodeItem *n = nodes_[index];
  const QRectF node = n->isVisible() ? QRectF(n->pos(), QSizeF(kWidth, n->height())) : zones_[workflow_->zoneOf(index)]->band();
  if (viewport()->rect().adjusted(12, 12, -12, -12).contains(mapFromScene(node).boundingRect())) {
    pan_.stop();
    return;
  }
  pan_.stop();
  pan_.setStartValue(mapToScene(viewport()->rect()).boundingRect().center());
  pan_.setEndValue(node.center());
  pan_.start();
}

void Canvas::pointAt(int node) {
  if (node < 0 || node >= nodes_.size())
    return;
  selectNode(node);
  panTo(node);
}

void Canvas::resizeEvent(QResizeEvent *event) {
  QGraphicsView::resizeEvent(event);
  showRunning();
}

int Canvas::selectedNode() const {
  const QVector<int> s = selectedNodes();
  return s.size() == 1 ? s.first() : -1;
}

QVector<int> Canvas::selectedNodes() const {
  QVector<int> s;
  for (NodeItem *n : nodes_)
    if (n->isSelected())
      s << n->index();
  return s;
}

/* the kind of the last step before that makes the file of this input */
Work Canvas::sourceOf(int node, const Pin &pin) const {
  const QVector<Pin> &inputs = workflow_->nodes()[node].inputs;
  int from = -1;
  for (const Wire &w : workflow_->wires())
    if (!w.isOrder() && w.to == node && &inputs[w.to_pin] == &pin)
      from = qMax(from, w.from);
  return from < 0 ? Work::Other : workOf(workflow_->nodes()[from]);
}

void Canvas::updateHighlight() {
  const QVector<int> s = selectedNodes();
  for (WireItem *w : wires_)
    w->setHighlighted(s.contains(w->wire().from) || s.contains(w->wire().to), !s.isEmpty());
}

void Canvas::setFileWiresVisible(bool on) {
  file_wires_ = on;
  for (WireItem *w : wires_)
    if (!w->wire().isOrder())
      w->show(on);
}

void Canvas::setOrderWiresVisible(bool on) {
  order_wires_ = on;
  for (WireItem *w : wires_)
    if (w->wire().isOrder())
      w->show(on);
  for (NodeItem *n : nodes_) // their marks for it
    n->update();
}

QImage Canvas::image(qreal scale) {
  const QRectF area = drawnRect().adjusted(-30, -30, 30, 30);
  scale = qMin(scale, 16000 / qMax(area.width(), area.height()));
  QImage img((area.size() * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
  img.fill(theme::kBackground);
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);
  scene()->render(&p, QRectF(), area);
  return img;
}

void Canvas::zoom(qreal factor) {
  const qreal now = transform().m11();
  factor = qBound(0.1 / now, factor, 4.0 / now);
  scale(factor, factor);
}

void Canvas::wheelEvent(QWheelEvent *event) {
  pan_.stop(); // the person goes first
  /* a trackpad scrolls, a mouse wheel zooms; with Control (Command) both zoom */
  if (event->phase() != Qt::NoScrollPhase && !(event->modifiers() & Qt::ControlModifier)) {
    QGraphicsView::wheelEvent(event);
    return;
  }
  zoom(std::pow(1.0015, event->angleDelta().y()));
  event->accept();
}

bool Canvas::viewportEvent(QEvent *event) {
  if (event->type() == QEvent::NativeGesture) {
    auto *g = static_cast<QNativeGestureEvent *>(event);
    if (g->gestureType() == Qt::ZoomNativeGesture) {
      zoom(1 + g->value());
      return true;
    }
  }
  return QGraphicsView::viewportEvent(event);
}

QPointF Canvas::pinPoint(int node, int pin, bool output) const {
  return output ? nodes_[node]->outputPoint(pin) : nodes_[node]->inputPoint(pin);
}

Canvas::Hit Canvas::hit(QPointF at) const {
  Hit h;
  const qreal distance = qMax(qreal(11), 9 / transform().m11());
  for (NodeItem *n : nodes_) {
    const int pin = n->pinAt(at, distance, &h.output);
    if (pin >= 0) {
      h.node = n->index();
      h.pin = pin;
      return h;
    }
  }
  for (NodeItem *n : nodes_)
    if (n->isVisible() && QRectF(n->pos(), QSizeF(kWidth, n->height())).contains(at))
      h.node = n->index(); // the last one is drawn on top
  return h;
}

bool Canvas::fits(const Hit &t) const {
  if (t.node < 0 || t.node == start_.node || (t.pin >= 0 && t.output == start_.output))
    return false;
  const Node &a = nodes_[start_.node]->node(), &b = nodes_[t.node]->node();
  if (start_.output) {
    const QString type = a.outputs[start_.pin].type;
    if (t.pin < 0)
      return b.kind == NodeKind::Described && commandAccepts(*b.description, type);
    const int rule = b.inputs[t.pin].rule;
    return rule >= 0 && accepts(b.description->described["inputs"].toArray().at(rule)["type"].toString(), type);
  }
  const int rule = a.inputs[start_.pin].rule;
  if (rule < 0)
    return false;
  const QString type = a.description->described["inputs"].toArray().at(rule)["type"].toString();
  for (int i = 0; i < b.outputs.size(); i++)
    if ((t.pin < 0 || t.pin == i) && accepts(type, b.outputs[i].type))
      return true;
  return false;
}

void Canvas::endWire() {
  delete drawn_;
  drawn_ = nullptr;
}

void Canvas::mousePressEvent(QMouseEvent *event) {
  pan_.stop();
  if (event->button() == Qt::LeftButton && !drawn_) {
    const Hit h = hit(mapToScene(event->position().toPoint()));
    if (event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) { // more steps
      setFocus();
      if (h.node >= 0) {
        picking_ = true;
        nodes_[h.node]->setSelected(!nodes_[h.node]->isSelected());
        event->accept();
        return;
      }
      setDragMode(RubberBandDrag); // a frame around them, until the button is released
      QMouseEvent add(event->type(), event->position(), event->globalPosition(), event->button(), event->buttons(), Qt::ControlModifier);
      QGraphicsView::mousePressEvent(&add);
      event->accept();
      return;
    }
    if (h.pin >= 0) {
      setFocus();
      start_ = h;
      drawn_ = new QGraphicsPathItem;
      drawn_->setZValue(3);
      scene()->addItem(drawn_);
      mouseMoveEvent(event);
      return;
    }
    ZonePart part;
    const QPointF at = mapToScene(event->position().toPoint());
    const int zone = h.node < 0 ? zoneAt(at, &part) : -1;
    if (zone >= 0) {
      setFocus();
      event->accept();
      if (part == ZonePart::Fold)
        setFolded(zone, !workflow_->zones()[zone].folded);
      else if (part == ZonePart::Head) {
        held_zone_ = zone;
        held_at_ = at;
      }
      else if (zones_run_) // queued: the run may change the drawing
        emit runZoneRequested(zone, part == ZonePart::RunOn);
      return;
    }
  }
  QGraphicsView::mousePressEvent(event);
}

void Canvas::mouseMoveEvent(QMouseEvent *event) {
  if (held_zone_ >= 0) {
    const QPointF by = mapToScene(event->position().toPoint()) - held_at_;
    held_at_ += by;
    placing_ = true;
    for (int i = workflow_->zones()[held_zone_].first; i <= workflow_->zones()[held_zone_].last; i++) {
      nodes_[i]->setPos(nodes_[i]->pos() + by);
      workflow_->setPosition(i, nodes_[i]->pos());
    }
    placing_ = false;
    foldZones();
    event->accept();
    return;
  }
  if (!drawn_) {
    QGraphicsView::mouseMoveEvent(event);
    return;
  }
  const QPointF at = mapToScene(event->position().toPoint());
  const Hit h = hit(at);
  const bool good = fits(h);
  QPointF a = pinPoint(start_.node, start_.pin, start_.output);
  QPointF b = good && h.pin >= 0 ? pinPoint(h.node, h.pin, h.output) : at;
  if (!start_.output)
    std::swap(a, b);
  const qreal d = qMax(qreal(40), std::abs(b.x() - a.x()) / 2);
  QPainterPath path(a);
  path.cubicTo(a + QPointF(d, 0), b - QPointF(d, 0), b);
  drawn_->setPath(path);
  const Node &n = nodes_[start_.node]->node();
  drawn_->setPen(QPen(theme::line(workOf(n)), good ? 4 : 2,
                      good ? Qt::SolidLine : Qt::DotLine, Qt::RoundCap));
  event->accept();
}

void Canvas::mouseReleaseEvent(QMouseEvent *event) {
  if (picking_ && event->button() == Qt::LeftButton) { // Qt would take it as a click on nothing and clear the selection
    picking_ = false;
    event->accept();
    return;
  }
  if (held_zone_ >= 0 && event->button() == Qt::LeftButton) {
    held_zone_ = -1;
    updateSceneRect();
    emit nodeMoved();
    event->accept();
    return;
  }
  if (!drawn_ || event->button() != Qt::LeftButton) {
    const bool held = scene()->mouseGrabberItem();
    QGraphicsView::mouseReleaseEvent(event);
    if (dragMode() == RubberBandDrag && event->button() == Qt::LeftButton)
      setDragMode(ScrollHandDrag);
    if (held && !scene()->mouseGrabberItem())
      updateSceneRect();
    return;
  }
  const QPointF at = mapToScene(event->position().toPoint());
  const Hit h = hit(at), s = start_;
  const qreal length = QLineF(at, pinPoint(s.node, s.pin, s.output)).length();
  endWire();
  event->accept();
  if (h.node == s.node || length < 20) { // a click on a pin selects its node
    selectNode(s.node);
    return;
  }
  /* the receiver may replace the workflow: nothing of it is used after these */
  if (h.node < 0) {
    if (s.output)
      emit addRequested(at, s.node, s.pin);
  }
  else if (h.pin >= 0 && h.output == s.output)
    ; // two inputs or two outputs
  else if (s.output)
    emit connectRequested(s.node, s.pin, h.node, h.pin);
  else
    emit connectRequested(h.node, h.pin, s.node, s.pin);
}

void Canvas::mouseDoubleClickEvent(QMouseEvent *event) {
  const QPointF at = mapToScene(event->position().toPoint());
  ZonePart part;
  if (workflow_ && hit(at).node < 0 && zoneAt(at, &part) >= 0)
    mousePressEvent(event); // two quick clicks
  else if (event->button() == Qt::LeftButton && workflow_ && hit(at).node < 0)
    emit addRequested(at, -1, -1);
  else
    QGraphicsView::mouseDoubleClickEvent(event);
}

void Canvas::contextMenuEvent(QContextMenuEvent *event) {
  if (!workflow_ || drawn_)
    return;
  const QPointF at = mapToScene(event->pos());
  const int node = hit(at).node;
  int wire = -1;
  ZonePart part;
  if (const int zone = node < 0 ? zoneAt(at, &part) : -1; zone >= 0) {
    event->accept();
    emit zoneMenuRequested(event->globalPos(), zone);
    return;
  }
  if (node >= 0) {
    if (!nodes_[node]->isSelected()) // else the menu is for all that are selected
      selectNode(node);
  }
  else
    for (int i = 0; i < wires_.size(); i++) // files before the running order
      if (wires_[i]->isVisible() && wires_[i]->shape().contains(at) && (wire < 0 || !wires_[i]->wire().isOrder()))
        wire = i;
  event->accept();
  emit menuRequested(event->globalPos(), at, node, wire);
}

/* past folded zones; the same node if there is none */
int Canvas::nextShown(int node, int by) const {
  for (int i = node + by; i >= 0 && i < nodes_.size(); i += by)
    if (nodes_[i]->isVisible())
      return i;
  return qMax(node, 0);
}

void Canvas::keyPressEvent(QKeyEvent *event) {
  const QVector<int> selected = selectedNodes();
  const int now = selected.isEmpty() ? -1 : selected.last();
  if (event->key() == Qt::Key_Escape && drawn_)
    endWire();
  else if (event->matches(QKeySequence::SelectAll))
  { // what is folded is not seen, so it is not taken
    QVector<int> seen;
    for (NodeItem *n : nodes_)
      if (n->isVisible())
        seen << n->index();
    selectNodes(seen);
  }
  else if (now >= 0 && (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace))
    emit deleteRequested();
  else if (event->key() == Qt::Key_Down || event->key() == Qt::Key_Right)
    selectNode(nextShown(now, 1));
  else if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Left)
    selectNode(nextShown(now, -1));
  else
    QGraphicsView::keyPressEvent(event);
}

void Canvas::changeEvent(QEvent *event) {
  if (event->type() == QEvent::PaletteChange)
    setBackgroundBrush(theme::kBackground);
  QGraphicsView::changeEvent(event);
}

} // namespace hub
