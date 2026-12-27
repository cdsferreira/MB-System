/*--------------------------------------------------------------------
 *    The MB-system:  hub_map.cc    27/12/2026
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
#include "hub_map.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QRubberBand>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

#include "hub_history.h"

namespace hub {

namespace {

constexpr int kMostPoints = 600; // of one file
constexpr double kNear = 8;      // pixels
constexpr double kPi = 3.14159265358979323846;

/* longitude and latitude are the 8th and 9th value of a line */
bool position(const QByteArray &line, QPointF *at) {
  if (line.startsWith('#'))
    return false;
  int field = 0;
  double value[2] = {0, 0};
  for (int i = 0; i < line.size() && field < 9;) {
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
      i++;
    const int from = i;
    while (i < line.size() && line[i] != ' ' && line[i] != '\t')
      i++;
    if (i == from)
      break;
    bool ok = true;
    if (field >= 7)
      value[field - 7] = line.mid(from, i - from).toDouble(&ok);
    if (!ok)
      return false;
    field++;
  }
  *at = QPointF(value[0], value[1]);
  return field == 9 && std::isfinite(value[0]) && std::abs(value[0]) <= 360 && std::abs(value[1]) <= 90 && (value[0] != 0 || value[1] != 0);
}

/* standard output, or what was said as *error */
QByteArray gmt(const QStringList &arguments, const QString &folder, const std::atomic<bool> &cancel, QString *error) {
  const QString path = QStandardPaths::findExecutable("gmt");
  if (path.isEmpty()) {
    *error = "GMT (gmt) was not found";
    return {};
  }
  QProcess p;
  p.setWorkingDirectory(folder); // no gmt.conf or gmt.history of the data folder
  p.start(path, arguments + QStringList{"--GMT_HISTORY=false"}, QIODevice::ReadOnly);
  QElapsedTimer t;
  t.start();
  while (!p.waitForFinished(50) && p.state() != QProcess::NotRunning)
    if (cancel || t.elapsed() > 120000) {
      p.kill();
      p.waitForFinished(1000);
      *error = "it took too long";
      return {};
    }
  if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
    *error = QString::fromUtf8(p.readAllStandardError()).simplified().left(200);
    if (error->isEmpty())
      *error = "GMT cannot read it";
    return {};
  }
  return p.readAllStandardOutput();
}

struct GridInfo {
  double west = 0, east = 0, south = 0, north = 0, low = 0, high = 0, dx = 0, dy = 0;
  int columns = 0, rows = 0;
  bool geographic = false, pixels = false; // pixels: the values belong to cells, not to points
};

bool readInfo(const QString &grid, const QString &folder, const std::atomic<bool> &cancel, GridInfo *g, QString *error) {
  const QString t = QString::fromUtf8(gmt({"grdinfo", grid}, folder, cancel, error));
  auto number = [&t](const char *name) {
    const QRegularExpressionMatch m = QRegularExpression(QString("\\b%1: (\\S+)").arg(name)).match(t);
    return m.hasMatch() ? m.captured(1).toDouble() : std::numeric_limits<double>::quiet_NaN();
  };
  if (!error->isEmpty())
    return false;
  g->west = number("x_min"), g->east = number("x_max"), g->south = number("y_min"), g->north = number("y_max");
  g->low = number("v_min"), g->high = number("v_max"), g->dx = number("x_inc"), g->dy = number("y_inc");
  g->columns = int(number("n_columns")), g->rows = int(number("n_rows"));
  g->geographic = t.contains("[Geographic grid]");
  g->pixels = t.contains("Pixel node registration");
  if (!(g->east > g->west) || !(g->north > g->south) || g->columns < 2 || g->rows < 2 || !(g->dx > 0) || !(g->dy > 0)) {
    *error = "not a grid that GMT can read";
    return false;
  }
  if (!g->geographic && (g->west < -360 || g->east > 360 || g->south < -90 || g->north > 90)) {
    *error = "not in longitude and latitude";
    return false;
  }
  return true;
}

/* the colours of the palette haxby of GMT, from low to high */
QRgb haxby(double f) {
  static const int c[][3] = {{37, 57, 175}, {40, 127, 251}, {50, 190, 255}, {106, 235, 255}, {138, 236, 174}, {205, 255, 162},
                             {240, 236, 121}, {255, 189, 87}, {255, 161, 68}, {255, 186, 133}, {255, 255, 255}};
  const double x = qBound(0.0, f, 1.0) * 10;
  const int i = qMin(9, int(x));
  auto mix = [&](int k) { return int(c[i][k] + (c[i + 1][k] - c[i][k]) * (x - i) + 0.5); };
  return qRgb(mix(0), mix(1), mix(2));
}

/* light from the northwest */
void paint(MapLayer *l, MapColors colors) {
  const int nx = l->columns, ny = l->rows;
  auto z = [&](int x, int y) { return l->values[qBound(0, y, ny - 1) * nx + qBound(0, x, nx - 1)]; };
  auto slope = [&](int x, int y) {
    const float here = z(x, y);
    auto side = [here](float v) { return std::isnan(v) ? here : v; };
    return double(side(z(x + 1, y)) - side(z(x - 1, y))) + double(side(z(x, y + 1)) - side(z(x, y - 1)));
  };
  double sum = 0;
  qint64 n = 0;
  for (int y = 0; y < ny; y += 3)
    for (int x = 0; x < nx; x += 3)
      if (!std::isnan(z(x, y))) {
        sum += std::pow(slope(x, y), 2);
        n++;
      }
  const double usual = n > 0 && sum > 0 ? std::sqrt(sum / n) * 1.5 : 1, range = l->high > l->low ? l->high - l->low : 1;
  l->image = QImage(nx, ny, QImage::Format_ARGB32_Premultiplied);
  for (int y = 0; y < ny; y++) {
    QRgb *line = reinterpret_cast<QRgb *>(l->image.scanLine(y));
    for (int x = 0; x < nx; x++) {
      const float v = z(x, y);
      if (std::isnan(v)) {
        line[x] = 0;
        continue;
      }
      const double shade = std::tanh(slope(x, y) / usual), f = (v - l->low) / range;
      if (colors == MapColors::Grey) { // quiet, so that lines and own grids stand out
        const int g = qBound(0, int(105 + 70 * qBound(0.0, f, 1.0) + 24 * shade), 255);
        line[x] = v > 0 ? qRgb(qMin(255, g + 14), qMin(255, g + 9), g - 6) : qRgb(g - 6, g, qMin(255, g + 7)); // land a little warmer
      }
      else {
        const QRgb c = haxby(f);
        const double k = 1 + 0.35 * shade;
        line[x] = qRgb(qMin(255, int(qRed(c) * k)), qMin(255, int(qGreen(c) * k)), qMin(255, int(qBlue(c) * k)));
      }
    }
  }
}

QString degrees(double v, bool longitude, int decimals = 3) {
  if (longitude)
    v = std::remainder(v, 360);
  const double a = std::abs(v);
  int whole = int(a);
  double minutes = (a - whole) * 60;
  if (minutes >= 60 - 0.5 * std::pow(10, -decimals)) {
    minutes = 0;
    whole++;
  }
  return QString::fromUtf8("%1\u00B0%2'%3").arg(whole).arg(minutes, decimals ? 3 + decimals : 2, 'f', decimals, QChar('0')).arg(longitude ? (v < 0 ? "W" : "E") : (v < 0 ? "S" : "N"));
}

} // namespace

QPolygonF readNavigation(const QString &fnv) {
  QPolygonF points;
  QFile f(fnv);
  if (!f.open(QIODevice::ReadOnly))
    return points;
  auto add = [&points](const QByteArray &line) {
    QPointF p;
    if (!position(line, &p))
      return;
    if (!points.isEmpty()) // on across 180 degrees
      p.rx() += 360 * std::round((points.last().x() - p.x()) / 360);
    if (points.isEmpty() || p != points.last())
      points << p;
  };
  if (f.size() < kMostPoints * 512) {
    QVector<QByteArray> lines;
    while (!f.atEnd())
      lines << f.readLine(4096);
    const int step = qMax(1, int(lines.size() / kMostPoints));
    for (int i = 0; i < lines.size(); i += step)
      add(lines[i]);
    if (!lines.isEmpty())
      add(lines.last());
    return points;
  }
  /* a large file: a line here and there, without reading all of it */
  for (int i = 0; i < kMostPoints; i++) {
    f.seek(f.size() / kMostPoints * i);
    if (i > 0)
      f.readLine(4096); // the rest of a line
    QByteArray line = f.readLine(4096);
    while (i == 0 && line.startsWith('#'))
      line = f.readLine(4096);
    add(line);
  }
  f.seek(f.size() - 2000); // the end
  const QList<QByteArray> last = f.readAll().trimmed().split('\n');
  if (last.size() > 1)
    add(last.last());
  return points;
}

QString navigationOf(const QString &swath) {
  const QString processed = processedFile(swath);
  for (const QString &f : {processed.isEmpty() ? QString() : processed + ".fnv", swath + ".fnv"})
    if (!f.isEmpty() && QFileInfo(f).size() > 0)
      return f;
  return {};
}

float MapLayer::valueAt(QPointF at) const {
  if (!contains(at))
    return std::numeric_limits<float>::quiet_NaN();
  const int x = qBound(0, int((at.x() - area.left()) / area.width() * columns), columns - 1);
  const int y = qBound(0, int((area.bottom() - at.y()) / area.height() * rows), rows - 1);
  return values[y * columns + x];
}

MapLayer makeLayer(const QString &grid, QRectF area, QSize pixels, MapColors colors, double low, double high, const QString &temporary, const std::atomic<bool> &cancel) {
  MapLayer l;
  GridInfo g;
  if (!readInfo(grid, temporary, cancel, &g, &l.error))
    return l;
  l.whole = QRectF(QPointF(g.west, g.south), QPointF(g.east, g.north));
  /* the same place may be 360 degrees away in the grid */
  double shift = 0;
  if (area.isEmpty())
    area = QRectF(QPointF(g.west, g.south), QPointF(g.east, g.north));
  else
    for (const double s : {0.0, 360.0, -360.0})
      if (qMin(g.east, area.right() + s) - qMax(g.west, area.left() + s) > qMin(g.east, area.right() + shift) - qMax(g.west, area.left() + shift) + 1e-9)
        shift = s;
  const double first = g.west, bottom = g.south;
  auto down = [](double v, double from, double step) { return from + std::floor((v - from) / step) * step; };
  auto up = [](double v, double from, double step) { return from + std::ceil((v - from) / step) * step; };
  const double west = qMax(g.west, down(area.left() + shift, first, g.dx)), east = qMin(g.east, up(area.right() + shift, first, g.dx));
  const double south = qMax(g.south, down(area.top(), bottom, g.dy)), north = qMin(g.north, up(area.bottom(), bottom, g.dy));
  if (!(east - west > g.dx * 0.5) || !(north - south > g.dy * 0.5)) {
    l.error = "it does not cover this area";
    return l;
  }
  auto exact = [](double v) { return QString::number(v, 'g', 15); };
  const QString region = QString("-R%1/%2/%3/%4").arg(exact(west), exact(east), exact(south), exact(north));
  const QString part = temporary + '/' + QUuid::createUuid().toString(QUuid::Id128) + ".grd";
  /* not many more values than pixels */
  const double nx = (east - west) / g.dx, ny = (north - south) / g.dy;
  const double thin = qMax(1.0, qMin(nx / qMax(200, pixels.width()), ny / qMax(200, pixels.height())));
  QStringList cut = {"grdcut", grid, region, "-G" + part};
  if (thin > 1.5 || nx * ny > 2e7)
    cut = QStringList{"grdsample", grid, region, "-nn", QString("-I%1+n/%2+n").arg(qMax(2, int(nx / thin))).arg(qMax(2, int(ny / thin))), "-G" + part};
  gmt(cut, temporary, cancel, &l.error);
  GridInfo p;
  if (l.error.isEmpty() && readInfo(part, temporary, cancel, &p, &l.error)) {
    const QByteArray z = gmt({"grd2xyz", part, "-ZTLf"}, temporary, cancel, &l.error);
    if (l.error.isEmpty() && z.size() != qsizetype(p.columns) * p.rows * 4)
      l.error = "GMT gave another number of values";
    if (l.error.isEmpty()) {
      l.columns = p.columns;
      l.rows = p.rows;
      l.values.resize(qsizetype(p.columns) * p.rows);
      memcpy(l.values.data(), z.constData(), size_t(z.size()));
      /* the image covers the cells, half a cell more than the points */
      const double x = p.pixels ? 0 : p.dx / 2, y = p.pixels ? 0 : p.dy / 2;
      l.area = QRectF(QPointF(p.west - shift - x, p.south - y), QPointF(p.east - shift + x, p.north + y));
      l.low = low, l.high = high;
      if (!(low < high)) {
        l.low = colors == MapColors::Haxby ? g.low : p.low;
        l.high = colors == MapColors::Haxby ? g.high : p.high;
      }
      paint(&l, colors);
    }
  }
  QFile::remove(part);
  return l;
}

/*--------------------------------------------------------------------*/

MapView::MapView(QWidget *parent) : QWidget(parent) {
  setMouseTracking(true);
  setFocusPolicy(Qt::StrongFocus);
  setMinimumSize(160, 140);
  setAccessibleName("Map of the survey");
}

QRectF MapView::bounds() const {
  QRectF r;
  for (const Line &l : lines_)
    if (!l.points.isEmpty()) { // also a single point
      const QRectF b = l.points.boundingRect().adjusted(-1e-5, -1e-5, 1e-5, 1e-5);
      r = r.isNull() ? b : r.united(b);
    }
  if (QRectF g = layers_[1].whole; !g.isEmpty()) {
    if (!r.isNull())
      g.translate(360 * std::round((r.center().x() - g.center().x()) / 360), 0);
    if (r.isNull() || g.intersects(r)) // not a grid of another place
      r = r.isNull() ? g : r.united(g);
  }
  return r;
}

void MapView::setLines(const QVector<Line> &lines) {
  const bool was_empty = isEmpty();
  lines_ = lines;
  /* all on the same side of 180 degrees */
  double first = 0;
  bool found = false;
  for (Line &l : lines_) {
    if (l.points.isEmpty())
      continue;
    if (!found)
      first = l.points.first().x();
    found = true;
    l.points.translate(360 * std::round((first - l.points.first().x()) / 360), 0);
  }
  if (was_empty || fitted_)
    fit();
  update();
}

void MapView::setSwitchedOff(const QSet<QString> &off) {
  for (Line &l : lines_)
    l.on = !off.contains(l.path);
  update();
}

void MapView::setSelected(const QStringList &paths) {
  selected_ = QSet<QString>(paths.begin(), paths.end());
  update();
}

QStringList MapView::selected() const {
  QStringList s;
  for (const Line &l : lines_)
    if (selected_.contains(l.path))
      s << l.path;
  return s;
}

void MapView::setLayer(int which, const MapLayer &layer) {
  const QRectF before = bounds();
  layers_[which] = layer;
  if (fitted_ && bounds() != before) // the grid came later than the lines
    fit();
  update();
}

double MapView::squeeze() const { return qMax(0.05, std::cos(middle_ * kPi / 180)); }

QPointF MapView::toScreen(QPointF p) const {
  return {width() / 2.0 + (p.x() - center_.x()) * scale_ * squeeze(), height() / 2.0 - (p.y() - center_.y()) * scale_};
}
QPointF MapView::toMap(QPointF p) const {
  if (scale_ <= 0)
    return {};
  return {center_.x() + (p.x() - width() / 2.0) / scale_ / squeeze(), center_.y() - (p.y() - height() / 2.0) / scale_};
}
QRectF MapView::shownArea() const { return scale_ <= 0 ? QRectF() : QRectF(toMap(QPointF(0, height())), toMap(QPointF(width(), 0))); }

void MapView::fit() {
  const QRectF b = bounds();
  fitted_ = true;
  if (b.isEmpty()) {
    scale_ = 0;
    update();
    return;
  }
  center_ = b.center();
  middle_ = center_.y();
  scale_ = qBound(0.5, 0.88 * qMin(width() / (b.width() * squeeze()), height() / b.height()), 1e7);
  update();
  emit moved();
}

bool MapView::zoomTo(const QStringList &paths) {
  const QSet<QString> wanted(paths.begin(), paths.end());
  QRectF b;
  for (const Line &l : lines_)
    if (!l.points.isEmpty() && wanted.contains(l.path)) {
      const QRectF r = l.points.boundingRect().adjusted(-1e-4, -1e-4, 1e-4, 1e-4);
      b = b.isNull() ? r : b.united(r);
    }
  if (b.isNull())
    return false;
  center_ = b.center();
  middle_ = center_.y();
  scale_ = qBound(0.5, 0.8 * qMin(width() / (b.width() * squeeze()), height() / b.height()), 1e7);
  fitted_ = false;
  update();
  emit moved();
  return true;
}

void MapView::zoom(double factor, QPointF at) {
  if (scale_ <= 0)
    return;
  const QPointF before = toMap(at);
  scale_ = qBound(0.5, scale_ * factor, 1e7);
  center_ += before - toMap(at);
  center_.setY(qBound(-90.0, center_.y(), 90.0));
  fitted_ = false;
  update();
  emit moved();
}

void MapView::resizeEvent(QResizeEvent *) {
  if (fitted_)
    fit();
  else
    emit moved();
}

static double distance(QPointF p, QPointF a, QPointF b) {
  const QPointF ab = b - a;
  const double n = QPointF::dotProduct(ab, ab), t = n > 0 ? qBound(0.0, QPointF::dotProduct(p - a, ab) / n, 1.0) : 0;
  const QPointF d = p - (a + ab * t);
  return std::hypot(d.x(), d.y());
}

QString MapView::lineAt(QPointF pixel) const {
  QString best;
  double nearest = kNear;
  for (const Line &l : lines_) {
    QPointF before;
    for (int i = 0; i < l.points.size(); i++) {
      const QPointF p = toScreen(l.points[i]);
      const double d = distance(pixel, i ? before : p, p);
      if (d < nearest) {
        nearest = d;
        best = l.path;
      }
      before = p;
    }
  }
  return best;
}

void MapView::choose(const QStringList &paths, bool more) {
  QSet<QString> now(paths.begin(), paths.end());
  if (more) {
    const QSet<QString> added = now;
    now = selected_;
    if (added.size() == 1 && now.contains(*added.begin()))
      now -= added;
    else
      now += added;
  }
  if (now == selected_)
    return;
  selected_ = now;
  update();
  emit selectionChanged(selected());
}

/* A click selects a line, with Shift or Ctrl (Command) more of them; a frame with Shift selects all
 * that it touches; without a key the mouse moves the map. As in the drawing of the steps. */
void MapView::mousePressEvent(QMouseEvent *event) {
  if (event->button() != Qt::LeftButton)
    return;
  pressed_ = true;
  dragged_ = false;
  press_ = last_ = event->position();
}

void MapView::mouseMoveEvent(QMouseEvent *event) {
  const QPointF at = event->position();
  if (pressed_ && !(event->buttons() & Qt::LeftButton)) { // the release was lost
    pressed_ = false;
    delete band_;
    band_ = nullptr;
  }
  if (pressed_) {
    if (!dragged_ && (at - press_).manhattanLength() < 5)
      return;
    if (!dragged_ && (event->modifiers() & Qt::ShiftModifier)) {
      band_ = new QRubberBand(QRubberBand::Rectangle, this);
      band_->show();
    }
    dragged_ = true;
    if (band_)
      band_->setGeometry(QRect(press_.toPoint(), at.toPoint()).normalized());
    else if (scale_ > 0) {
      setCursor(Qt::ClosedHandCursor);
      center_ += toMap(last_) - toMap(at);
      center_.setY(qBound(-90.0, center_.y(), 90.0));
      fitted_ = false;
      update();
      emit moved();
    }
    last_ = at;
    return;
  }
  if (scale_ <= 0)
    return;
  const QPointF p = toMap(at);
  QString text = degrees(p.y(), false) + "  " + degrees(p.x(), true);
  for (int i : {1, 0})
    if (const float v = layers_[i].valueAt(p); !std::isnan(v)) {
      text += QString("  %1").arg(v, 0, 'f', std::abs(v) < 100 ? 2 : 1);
      break;
    }
  const QString line = lineAt(at);
  setCursor(line.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
  if (!line.isEmpty())
    text += "  " + QFileInfo(line).fileName();
  emit pointed(text);
}

void MapView::mouseReleaseEvent(QMouseEvent *event) {
  if (event->button() != Qt::LeftButton || !pressed_)
    return;
  pressed_ = false;
  unsetCursor();
  const bool more = event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
  if (band_) {
    const QRectF frame = band_->geometry();
    delete band_;
    band_ = nullptr;
    QStringList in;
    for (const Line &l : lines_) {
      QPainterPath path;
      for (int i = 0; i < l.points.size(); i++)
        i ? path.lineTo(toScreen(l.points[i])) : path.moveTo(toScreen(l.points[i]));
      bool hit = false;
      for (int i = 0; i < l.points.size() && !hit; i++) {
        const QPointF a = toScreen(l.points[qMax(0, i - 1)]), b = toScreen(l.points[i]);
        const QLineF s(a, b);
        hit = frame.contains(b);
        for (const QLineF &side : {QLineF(frame.topLeft(), frame.topRight()), QLineF(frame.topRight(), frame.bottomRight()), QLineF(frame.bottomRight(), frame.bottomLeft()), QLineF(frame.bottomLeft(), frame.topLeft())})
          hit = hit || s.intersects(side) == QLineF::BoundedIntersection;
      }
      if (hit)
        in << l.path;
    }
    QSet<QString> all = selected_ + QSet<QString>(in.begin(), in.end());
    choose(QStringList(all.begin(), all.end()), false);
  }
  else if (!dragged_) {
    const QString line = lineAt(event->position());
    if (!line.isEmpty() || !more)
      choose(line.isEmpty() ? QStringList() : QStringList{line}, more);
  }
}

void MapView::mouseDoubleClickEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton)
    zoom(2, event->position());
}

void MapView::wheelEvent(QWheelEvent *event) {
  const double steps = event->pixelDelta().isNull() ? event->angleDelta().y() / 120.0 : event->pixelDelta().y() / 40.0;
  zoom(std::pow(1.25, qBound(-4.0, steps, 4.0)), event->position());
  event->accept();
}

void MapView::keyPressEvent(QKeyEvent *event) {
  const QPointF middle(width() / 2.0, height() / 2.0);
  switch (event->key()) {
  case Qt::Key_Plus: case Qt::Key_Equal: zoom(1.5, middle); break;
  case Qt::Key_Minus: zoom(1 / 1.5, middle); break;
  case Qt::Key_0: fit(); break;
  case Qt::Key_Escape: choose({}, false); break;
  default: QWidget::keyPressEvent(event);
  }
}

void MapView::contextMenuEvent(QContextMenuEvent *event) {
  const QString line = lineAt(event->pos());
  if (!line.isEmpty() && !selected_.contains(line))
    choose({line}, false);
  if (!selected_.isEmpty())
    emit menuWanted(event->globalPos());
}

void MapView::leaveEvent(QEvent *) { emit pointed(QString()); }

void MapView::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
  p.fillRect(rect(), QColor(222, 226, 230));
  if (scale_ <= 0) {
    p.setPen(QColor(90, 95, 100));
    p.drawText(rect().adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap, "The navigation of the survey appears here.");
    return;
  }
  for (const MapLayer &l : layers_)
    if (!l.image.isNull())
      p.drawImage(QRectF(toScreen(QPointF(l.area.left(), l.area.bottom())), toScreen(QPointF(l.area.right(), l.area.top()))), l.image);

  /* the net of longitude and latitude, steps of a map: degrees and minutes */
  static const double steps[] = {30, 20, 10, 5, 2, 1, 0.5, 1 / 3.0, 1 / 6.0, 1 / 12.0, 1 / 30.0, 1 / 60.0, 0.5 / 60, 0.2 / 60, 0.1 / 60, 0.05 / 60, 0.02 / 60, 0.01 / 60, 0.005 / 60, 0.002 / 60, 0.001 / 60};
  const QRectF shown = shownArea();
  QFont small = font();
  small.setPointSizeF(qMax(8.0, small.pointSizeF() - 2));
  p.setFont(small);
  auto label = [&p](QPointF at, const QString &text, Qt::Alignment where) {
    QRectF r = p.fontMetrics().boundingRect(text);
    r.moveTopLeft(at);
    if (where & Qt::AlignHCenter)
      r.moveLeft(at.x() - r.width() / 2);
    r.adjust(-2, 0, 2, 0);
    p.fillRect(r, QColor(255, 255, 255, 190));
    p.setPen(QColor(50, 55, 60));
    p.drawText(r, Qt::AlignCenter, text);
  };
  for (const bool longitude : {true, false}) {
    double step = steps[0];
    for (const double s : steps)
      if (s * scale_ * (longitude ? squeeze() : 1) >= (longitude ? 95 : 70))
        step = s;
    const double from = longitude ? shown.left() : shown.top(), to = longitude ? shown.right() : shown.bottom();
    const int decimals = step >= 1 / 60.0 ? 0 : step >= 0.1 / 60 ? 1 : step >= 0.01 / 60 ? 2 : 3;
    int n = 0;
    for (double k = std::ceil(from / step); k * step <= to && n < 60; k++, n++) {
      const QPointF at = toScreen(longitude ? QPointF(k * step, 0) : QPointF(0, k * step));
      p.setPen(QPen(QColor(60, 70, 80, 70), 1));
      longitude ? p.drawLine(QPointF(at.x(), 0), QPointF(at.x(), height())) : p.drawLine(QPointF(0, at.y()), QPointF(width(), at.y()));
      longitude ? label(QPointF(at.x(), 2), degrees(k * step, true, decimals), Qt::AlignHCenter) : label(QPointF(3, at.y() + 1), degrees(k * step, false, decimals), {});
    }
  }

  /* off, on, selected: the later ones are drawn on top */
  for (int pass = 0; pass < 3; pass++)
    for (const Line &l : lines_) {
      const bool chosen = selected_.contains(l.path);
      if ((pass == 2) != chosen || (pass < 2 && l.on != (pass == 1)) || l.points.isEmpty())
        continue;
      QPolygonF s;
      s.reserve(l.points.size());
      for (const QPointF &q : l.points)
        s << toScreen(q);
      if (!s.boundingRect().adjusted(-5, -5, 5, 5).intersects(rect()))
        continue;
      const Qt::PenStyle style = l.on ? Qt::SolidLine : Qt::DashLine;
      const QColor color = chosen ? QColor(225, 60, 0) : l.on ? QColor(20, 25, 35) : QColor(110, 115, 120);
      const qreal width = chosen ? 3.2 : l.on ? 1.6 : 1.2;
      p.setPen(QPen(QColor(255, 255, 255, chosen ? 230 : 150), width + 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      if (l.on || chosen)
        p.drawPolyline(s);
      p.setPen(QPen(color, width, style, Qt::RoundCap, Qt::RoundJoin));
      s.size() > 1 ? p.drawPolyline(s) : p.drawPoint(s.first());
      const QRectF size = s.boundingRect();
      if (!chosen && qMax(size.width(), size.height()) < 25)
        continue; // many short lines: no dots
      p.setPen(Qt::NoPen); // where it starts
      p.setBrush(color);
      p.drawEllipse(s.first(), width + 1, width + 1);
      p.setBrush(Qt::NoBrush);
    }

  /* scale: 1, 2 or 5 times a power of ten, in the middle of the map */
  const double metre = scale_ / 111195 * std::cos(qBound(-89.0, center_.y(), 89.0) * kPi / 180) * (squeeze() / qMax(0.05, std::cos(center_.y() * kPi / 180)));
  double length = std::pow(10, std::floor(std::log10(width() * 0.3 / metre)));
  for (const double f : {5.0, 2.0})
    if (length * f * metre <= width() * 0.3) {
      length *= f;
      break;
    }
  const QPointF end(width() - 12.0, height() - 12.0), start = end - QPointF(length * metre, 0);
  label(QPointF((start.x() + end.x()) / 2, end.y() - 8 - p.fontMetrics().height()), length >= 1000 ? QString("%1 km").arg(length / 1000) : QString("%1 m").arg(length), Qt::AlignHCenter);
  p.setPen(QPen(Qt::white, 5));
  p.drawLine(start, end);
  p.setPen(QPen(QColor(20, 25, 35), 2.5));
  p.drawLine(start, end);
}

/*--------------------------------------------------------------------*/

MapPanel::MapPanel(QWidget *parent) : QWidget(parent), temporary_(new QTemporaryDir) {
  view_ = new MapView;
  grid_ = new QComboBox;
  grid_->setAccessibleName("Grid");
  grid_->setToolTip("A grid that the script made, in the colours Haxby");
  grid_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  base_ = new QComboBox;
  base_->setAccessibleName("Background");
  base_->setToolTip("A grid below the others in quiet grey, for example GEBCO or a grid of an earlier survey, in longitude and latitude");
  base_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  auto *fit = new QToolButton;
  fit->setText("Fit");
  fit->setToolTip("Shows all lines and the grid (key 0)");
  open_ = new QPushButton("Open in 3D");
  open_->setToolTip("Opens the grid in mbgrdviz-qt");
  status_ = new QLabel;
  status_->setWordWrap(true);
  status_->hide();
  position_ = new QLabel(" ");
  position_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  auto *top = new QHBoxLayout;
  top->addWidget(new QLabel("Grid:"));
  top->addWidget(grid_, 1);
  top->addWidget(new QLabel("Below:"));
  top->addWidget(base_, 1);
  auto *below = new QHBoxLayout;
  below->addWidget(position_, 1);
  below->addWidget(fit);
  below->addWidget(open_);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->addLayout(top);
  layout->addWidget(view_, 1);
  layout->addWidget(status_);
  layout->addLayout(below);
  setGrids({});
  setBackground({});

  pool_.setMaxThreadCount(2);
  later_.setSingleShot(true);
  later_.setInterval(250);
  connect(&later_, &QTimer::timeout, this, &MapPanel::askLayers);
  connect(view_, &MapView::moved, this, [this] { later_.start(); });
  connect(view_, &MapView::pointed, position_, [this](const QString &t) { position_->setText(t.isEmpty() ? " " : t); });
  connect(view_, &MapView::menuWanted, this, &MapPanel::menuWanted);
  connect(fit, &QToolButton::clicked, view_, &MapView::fit);
  connect(grid_, &QComboBox::activated, this, [this] {
    open_->setEnabled(!gridShown().isEmpty());
    askLayer(1);
  });
  connect(base_, &QComboBox::activated, this, &MapPanel::chooseBackground);
  connect(open_, &QPushButton::clicked, this, [this] {
    const QString program = QStandardPaths::findExecutable("mbgrdviz-qt");
    if (program.isEmpty() || !QProcess::startDetached(program, {"-I", gridShown()}, QFileInfo(gridShown()).path())) {
      status_->setText("mbgrdviz-qt was not found.");
      status_->show();
    }
  });
}

MapPanel::~MapPanel() {
  cancel_ = true;
  pool_.clear();
  pool_.waitForDone();
  delete temporary_;
}

void MapPanel::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  if (old_)
    readLines();
  later_.start();
  emit shown();
}

static void swathIn(const SurveyItem &item, QStringList *files) {
  if (item.kind == SurveyItem::Kind::File && item.state != FileState::Missing)
    *files << item.path;
  for (const SurveyItem &i : item.items)
    swathIn(i, files);
}

void MapPanel::setSurvey(const SurveyItem &survey, const QSet<QString> &off) {
  files_.clear();
  swathIn(survey, &files_);
  files_.removeDuplicates();
  off_ = off;
  if (first_ != survey.path) { // another survey
    first_ = survey.path;
    ranges_[0] = ranges_[1] = {};
    wanted_.clear();
    view_->setLines({});
    view_->fit();
  }
  readLines();
}

void MapPanel::zoomTo(const QStringList &files) {
  if (files.isEmpty() || view_->zoomTo(files))
    return;
  if (waiting_ > 0 || old_ || view_->lines().isEmpty()) {
    wanted_ = files; // when the lines are there
    return;
  }
  status_->setText(files.size() == 1 ? "This file has no navigation (.fnv)." : "These files have no navigation (.fnv).");
  status_->show();
}

void MapPanel::readLines() {
  old_ = !isVisible();
  if (old_)
    return;
  const int number = ++lines_number_;
  const QStringList files = files_;
  const QHash<QString, Known> known = known_;
  waiting_++;
  pool_.start([this, number, files, known] {
    QHash<QString, Known> now;
    bool changed = known.size() != files.size();
    for (const QString &f : files) {
      if (cancel_)
        return;
      const QString fnv = navigationOf(f);
      const QString stamp = fnv.isEmpty() ? QString("none") : fnv + QString::number(QFileInfo(fnv).lastModified().toMSecsSinceEpoch());
      Known k = known.value(f);
      if (k.stamp != stamp) {
        k = {stamp, fnv.isEmpty() ? QPolygonF() : readNavigation(fnv)};
        changed = true;
      }
      now.insert(f, k);
    }
    QMetaObject::invokeMethod(this, [this, number, files, now, changed] {
      waiting_--;
      if (number != lines_number_)
        return;
      known_ = now;
      without_ = 0;
      QVector<MapView::Line> lines;
      for (const QString &f : files) {
        const Known k = now.value(f);
        without_ += k.points.isEmpty();
        lines << MapView::Line{f, k.points, !off_.contains(f)};
      }
      if (changed || view_->lines().size() != lines.size())
        view_->setLines(lines);
      tell();
      if (!wanted_.isEmpty()) {
        const QStringList wanted = wanted_;
        wanted_.clear();
        zoomTo(wanted);
      }
    }, Qt::QueuedConnection);
  });
}

void MapPanel::setGrids(const QStringList &grids) {
  const QString before = gridShown();
  const bool none = grid_->count() > 0 && grid_->currentIndex() == 0 && grid_->count() > 1; // chosen by hand
  QStringList now;
  for (int i = 1; i < grid_->count(); i++)
    now << grid_->itemData(i).toString();
  if (now != grids || grid_->count() == 0) {
    grid_->clear();
    grid_->addItem("none");
    for (const QString &g : grids)
      grid_->addItem(QFileInfo(g).fileName(), g);
    const int same = grid_->findData(before);
    grid_->setCurrentIndex(same > 0 ? same : none || grids.isEmpty() ? 0 : 1);
  }
  open_->setEnabled(!gridShown().isEmpty());
  if (isVisible())
    askLayer(1);
}

void MapPanel::showGrid(const QString &grid) {
  if (const int i = grid_->findData(grid); i > 0)
    grid_->setCurrentIndex(i);
}

QString MapPanel::gridShown() const { return grid_->currentData().toString(); }

bool MapPanel::setBackground(const QString &grid) {
  const bool there = QFileInfo(grid).isFile();
  background_ = there ? QFileInfo(grid).absoluteFilePath() : QString();
  ranges_[0] = {};
  base_->clear();
  base_->addItem("none");
  if (there)
    base_->addItem(QFileInfo(grid).fileName(), background_);
  base_->addItem("Choose a grid...");
  base_->setCurrentIndex(there ? 1 : 0);
  if (isVisible())
    askLayer(0);
  return there || grid.isEmpty();
}

void MapPanel::chooseBackground() {
  if (base_->currentIndex() == base_->count() - 1) {
    const QString path = QFileDialog::getOpenFileName(this, "Background of the Map", QFileInfo(background_).path(), "Grids (*.nc *.grd *.tif *.tiff);;All files (*)");
    if (path.isEmpty()) {
      base_->setCurrentIndex(background_.isEmpty() ? 0 : 1);
      return;
    }
    setBackground(path);
  }
  else if (base_->currentIndex() == 0)
    setBackground({});
  emit backgroundChanged(background_);
}

void MapPanel::askLayers() {
  if (!isVisible())
    return;
  askLayer(0);
  askLayer(1);
}

void MapPanel::askLayer(int which) {
  const QString grid = which ? gridShown() : background_;
  const QRectF s = view_->shownArea();
  const QString asked = grid.isEmpty() ? QString() : QString("%1 %2 %3 %4 %5 %6 %7 %8").arg(grid).arg(QFileInfo(grid).lastModified().toMSecsSinceEpoch())
                                                         .arg(s.left(), 0, 'g', 12).arg(s.top(), 0, 'g', 12).arg(s.width(), 0, 'g', 12).arg(s.height(), 0, 'g', 12).arg(view_->width()).arg(view_->height());
  if (asked == asked_[which] && !grid.isEmpty())
    return;
  asked_[which] = asked;
  const int number = ++numbers_[which];
  if (grid.isEmpty()) {
    view_->setLayer(which, {});
    tell();
    return;
  }
  const QFileInfo info(grid);
  const QString stamp = grid + QString::number(info.lastModified().toMSecsSinceEpoch());
  if (ranges_[which].stamp != stamp)
    ranges_[which] = {stamp, 0, 0};
  QRectF area = view_->shownArea();
  if (!area.isEmpty()) // a little more, for the next move
    area.adjust(-area.width() * 0.25, -area.height() * 0.25, area.width() * 0.25, area.height() * 0.25);
  area.setTop(qMax(-90.0, area.top()));
  area.setBottom(qMin(90.0, area.bottom()));
  const QSize pixels = view_->size() * 1.5 * view_->devicePixelRatioF();
  const Range range = ranges_[which];
  const QString temporary = temporary_->path();
  waiting_++;
  pool_.start([this, which, number, grid, area, pixels, range, temporary] {
    MapLayer l;
    if (!cancel_ && number == numbers_[which]) // else a newer one follows
      l = makeLayer(grid, area, pixels, which ? MapColors::Haxby : MapColors::Grey, range.low, range.high, temporary, cancel_);
    if (cancel_)
      return;
    QMetaObject::invokeMethod(this, [this, which, number, l] {
      waiting_--;
      if (number != numbers_[which])
        return;
      if (l.error.isEmpty()) {
        ranges_[which].low = l.low;
        ranges_[which].high = l.high;
      }
      view_->setLayer(which, l);
      tell();
    }, Qt::QueuedConnection);
  });
}

void MapPanel::tell() {
  QStringList t;
  if (without_ > 0)
    t << QString("%1 of %2 files have no navigation (.fnv); \"mbdatalist -I datalist.mb-1 -O\" makes it.").arg(without_).arg(files_.size());
  for (int i : {1, 0})
    if (const QString e = view_->layer(i).error; !e.isEmpty())
      t << QFileInfo(i ? gridShown() : background_).fileName() + ": " + e + ".";
  status_->setText(t.join('\n'));
  status_->setVisible(!t.isEmpty());
}

} // namespace hub
