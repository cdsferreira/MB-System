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
  bool backscatter = false;                // as mbgrid and mbmosaic name it
};

bool readInfo(const QString &grid, const QString &folder, const std::atomic<bool> &cancel, GridInfo *g, QString *error, bool anywhere = false) {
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
  g->backscatter = QRegularExpression("\\bv_max: \\S+ name: (Amplitude|Sidescan)\\s*$", QRegularExpression::MultilineOption).match(t).hasMatch();
  if (!(g->east > g->west) || !(g->north > g->south) || g->columns < 2 || g->rows < 2 || !(g->dx > 0) || !(g->dy > 0)) {
    *error = "not a grid that GMT can read";
    return false;
  }
  if (!anywhere && !g->geographic && (g->west < -360 || g->east > 360 || g->south < -90 || g->north > 90)) {
    *error = "not in longitude and latitude";
    return false;
  }
  return true;
}

/* to the lines of the grid */
double down(double v, double from, double step) { return from + std::floor((v - from) / step) * step; }
double up(double v, double from, double step) { return from + std::ceil((v - from) / step) * step; }

/* the part of an area of the grid g that the grid b covers as well */
void keepCommon(const GridInfo &g, const GridInfo &b, double *west, double *east, double *south, double *north) {
  const double x = g.dx * 0.01, y = g.dy * 0.01;
  *west = qMax(*west, up(b.west - x, g.west, g.dx)), *east = qMin(*east, down(b.east + x, g.west, g.dx));
  *south = qMax(*south, up(b.south - y, g.south, g.dy)), *north = qMin(*north, down(b.north + y, g.south, g.dy));
}

QString regionOf(double west, double east, double south, double north) {
  auto exact = [](double v) { return QString::number(v, 'g', 15); };
  return QString("-R%1/%2/%3/%4").arg(exact(west), exact(east), exact(south), exact(north));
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

QColor mixed(const QVector<QColor> &ramp, double f) {
  const double x = qBound(0.0, f, 1.0) * (ramp.size() - 1);
  const int i = qMin(int(ramp.size()) - 2, int(x));
  auto mix = [&](int a, int b) { return int(a + (b - a) * (x - i) + 0.5); };
  return QColor(mix(ramp[i].red(), ramp[i + 1].red()), mix(ramp[i].green(), ramp[i + 1].green()), mix(ramp[i].blue(), ramp[i + 1].blue()));
}

const QVector<QColor> &changeRamp() { // smaller, the same, larger
  static const QVector<QColor> c = {QColor(20, 80, 160), QColor(120, 175, 220), QColor(250, 250, 250), QColor(240, 140, 110), QColor(165, 15, 35)};
  return c;
}
const QColor kOnlyOne(150, 155, 160);

void paintChanges(MapLayer *l) {
  l->image = QImage(l->columns, l->rows, QImage::Format_ARGB32_Premultiplied);
  for (int y = 0; y < l->rows; y++) {
    QRgb *line = reinterpret_cast<QRgb *>(l->image.scanLine(y));
    for (int x = 0; x < l->columns; x++) {
      const float v = l->values[qsizetype(y) * l->columns + x];
      line[x] = std::isnan(v) ? 0 : std::isinf(v) ? kOnlyOne.rgb() : mixed(changeRamp(), (v - l->low) / (l->high - l->low)).rgb();
    }
  }
}

constexpr int kSteps = 256;

/* values of the whole grid from low to high, with as many cells between each two; of a large grid, of a part of its cells */
QVector<float> stepsOf(const QString &grid, const GridInfo &g, const QString &temporary, const std::atomic<bool> &cancel, QString *error) {
  const QString small = temporary + '/' + QUuid::createUuid().toString(QUuid::Id128) + ".grd";
  const double thin = std::sqrt(double(g.columns) * g.rows / 1e6);
  if (thin > 1)
    gmt({"grdsample", grid, "-nn", QString("-I%1+n/%2+n").arg(qMax(2, int(g.columns / thin))).arg(qMax(2, int(g.rows / thin))), "-G" + small}, temporary, cancel, error);
  const QByteArray z = error->isEmpty() ? gmt({"grd2xyz", thin > 1 ? small : grid, "-ZTLf"}, temporary, cancel, error) : QByteArray();
  QFile::remove(small);
  QVector<float> all(z.size() / 4), steps;
  memcpy(all.data(), z.constData(), size_t(all.size()) * 4);
  all.erase(std::remove_if(all.begin(), all.end(), [](float v) { return !std::isfinite(v); }), all.end());
  if (all.isEmpty())
    return steps;
  std::sort(all.begin(), all.end());
  for (int i = 0; i < kSteps; i++)
    steps << all[(all.size() - 1) * i / (kSteps - 1)];
  steps.first() = float(g.low); // also if these cells were left out
  steps.last() = float(g.high);
  return steps;
}

/* 0 for the lowest and 1 for the highest value */
double placeIn(const QVector<float> &steps, float v) {
  if (v <= steps.first() || v >= steps.last()) // also if many cells have this value
    return v >= steps.last();
  const auto low = std::lower_bound(steps.begin(), steps.end(), v), high = std::upper_bound(low, steps.end(), v);
  return qBound(0.0, (double(low - steps.begin()) + double(high - steps.begin()) - 1) / 2 / (steps.size() - 1), 1.0);
}

/* backscatter: no light, which would look like other values */
void paintGreys(MapLayer *l) {
  const double range = l->high > l->low ? l->high - l->low : 1;
  l->image = QImage(l->columns, l->rows, QImage::Format_ARGB32_Premultiplied);
  for (int y = 0; y < l->rows; y++) {
    QRgb *line = reinterpret_cast<QRgb *>(l->image.scanLine(y));
    for (int x = 0; x < l->columns; x++) {
      const float v = l->values[qsizetype(y) * l->columns + x];
      const int g = std::isnan(v) ? 0 : int(255 * (l->steps.isEmpty() ? qBound(0.0, (v - l->low) / range, 1.0) : placeIn(l->steps, v)) + 0.5);
      line[x] = std::isnan(v) ? 0 : qRgb(g, g, g);
    }
  }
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

bool saveDifference(const QString &grid, const QString &other, const QString &file, const QString &temporary, const std::atomic<bool> &cancel, QString *error) {
  GridInfo g, b;
  if (!readInfo(grid, temporary, cancel, &g, error, true) || !readInfo(other, temporary, cancel, &b, error, true))
    return false;
  if (g.geographic != b.geographic) {
    *error = "only one of the grids is in longitude and latitude";
    return false;
  }
  double west = g.west, east = g.east, south = g.south, north = g.north;
  keepCommon(g, b, &west, &east, &south, &north);
  if (!(east - west > g.dx * 0.5) || !(north - south > g.dy * 0.5)) {
    *error = "the grids do not cover the same area";
    return false;
  }
  const QString part = temporary + '/' + QUuid::createUuid().toString(QUuid::Id128), here = part + ".grd", there = part + ".other.grd", made = file + ".part";
  gmt({"grdcut", grid, regionOf(west, east, south, north), "-G" + here}, temporary, cancel, error);
  if (error->isEmpty())
    gmt({"grdsample", other, "-R" + here, "-nn", "-G" + there}, temporary, cancel, error);
  if (error->isEmpty())
    gmt({"grdmath", here, there, "SUB", "=", made}, temporary, cancel, error);
  if (error->isEmpty())
    gmt({"grdedit", made, "-D+zDifference+r" + QFileInfo(grid).fileName() + " minus " + QFileInfo(other).fileName()}, temporary, cancel, error);
  QFile::remove(here);
  QFile::remove(there);
  if (error->isEmpty() && ((QFileInfo::exists(file) && !QFile::remove(file)) || !QFile::rename(made, file)))
    *error = "the file cannot be written";
  if (!error->isEmpty())
    QFile::remove(made);
  return error->isEmpty();
}

MapLayer makeLayer(const QString &grid, QRectF area, QSize pixels, MapColors colors, double low, double high, const QString &temporary, const std::atomic<bool> &cancel, const QString &before, const QVector<float> &steps) {
  MapLayer l;
  GridInfo g, b;
  if (!readInfo(grid, temporary, cancel, &g, &l.error))
    return l;
  l.backscatter = g.backscatter;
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
  double west = qMax(g.west, down(area.left() + shift, first, g.dx)), east = qMin(g.east, up(area.right() + shift, first, g.dx));
  double south = qMax(g.south, down(area.top(), bottom, g.dy)), north = qMin(g.north, up(area.bottom(), bottom, g.dy));
  if (!before.isEmpty()) { // only where both are
    if (!readInfo(before, temporary, cancel, &b, &l.error))
      return l;
    keepCommon(g, b, &west, &east, &south, &north);
  }
  if (!(east - west > g.dx * 0.5) || !(north - south > g.dy * 0.5)) {
    l.error = "it does not cover this area";
    return l;
  }
  const QString region = regionOf(west, east, south, north);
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
      if (!before.isEmpty()) { // its values at the same places
        const QString old = part + ".before.grd";
        gmt({"grdsample", before, "-R" + part, "-nn", "-G" + old}, temporary, cancel, &l.error);
        const QByteArray o = l.error.isEmpty() ? gmt({"grd2xyz", old, "-ZTLf"}, temporary, cancel, &l.error) : QByteArray();
        QFile::remove(old);
        if (l.error.isEmpty() && o.size() != z.size())
          l.error = "GMT gave another number of values";
        if (l.error.isEmpty()) {
          l.difference = true;
          QVector<float> values(l.values.size()), sizes;
          memcpy(values.data(), o.constData(), size_t(o.size()));
          for (qsizetype i = 0; i < values.size(); i++) {
            float &v = l.values[i];
            if (std::isnan(v) != std::isnan(values[i]))
              v = std::numeric_limits<float>::infinity();
            else
              v -= values[i];
            if (std::isfinite(v) && v != 0)
              sizes << std::abs(v);
          }
          if (!(low < high) && !sizes.isEmpty()) { // a few large ones do not hide the others
            const auto most = sizes.begin() + (sizes.size() - 1) * 98 / 100;
            std::nth_element(sizes.begin(), most, sizes.end());
            l.high = *most;
            l.low = -l.high;
          }
          else if (!(low < high))
            l.low = -1, l.high = 1;
          paintChanges(&l);
        }
        QFile::remove(part);
        return l;
      }
      if (!(low < high)) {
        l.low = colors == MapColors::Grey ? p.low : g.low;
        l.high = colors == MapColors::Grey ? p.high : g.high;
      }
      if (g.backscatter && colors != MapColors::Grey) {
        if (colors == MapColors::Equalized)
          l.steps = steps.isEmpty() ? stepsOf(grid, g, temporary, cancel, &l.error) : steps;
        paintGreys(&l);
      }
      else
        paint(&l, colors);
    }
  }
  QFile::remove(part);
  return l;
}

bool greyPictures(const QString &grid, int pixels, const QString &temporary, const std::atomic<bool> &cancel, QImage *even, QImage *equalized, QString *error) {
  GridInfo g, p;
  if (!readInfo(grid, temporary, cancel, &g, error, true))
    return false;
  const QString small = temporary + '/' + QUuid::createUuid().toString(QUuid::Id128) + ".grd";
  const double thin = double(qMax(g.columns, g.rows)) / pixels;
  if (thin > 1)
    gmt({"grdsample", grid, "-nn", QString("-I%1+n/%2+n").arg(qMax(2, int(g.columns / thin))).arg(qMax(2, int(g.rows / thin))), "-G" + small}, temporary, cancel, error);
  const QString part = thin > 1 ? small : grid;
  const QByteArray z = error->isEmpty() && readInfo(part, temporary, cancel, &p, error, true) ? gmt({"grd2xyz", part, "-ZTLf"}, temporary, cancel, error) : QByteArray();
  QFile::remove(small);
  if (error->isEmpty() && z.size() != qsizetype(p.columns) * p.rows * 4)
    *error = "GMT gave another number of values";
  if (!error->isEmpty())
    return false;
  MapLayer l;
  l.columns = p.columns, l.rows = p.rows, l.low = g.low, l.high = g.high;
  l.values.resize(z.size() / 4);
  memcpy(l.values.data(), z.constData(), size_t(z.size()));
  paintGreys(&l);
  *even = l.image;
  l.steps = stepsOf(grid, g, temporary, cancel, error);
  paintGreys(&l);
  *equalized = l.image;
  return error->isEmpty();
}

/*--------------------------------------------------------------------*/

static void filesOf(const SurveyItem &item, QVector<const SurveyItem *> *files) {
  if (item.kind == SurveyItem::Kind::File && item.state != FileState::Missing)
    *files << &item;
  for (const SurveyItem &i : item.items)
    filesOf(i, files);
}

QHash<QString, LineLook> lineLooks(const SurveyItem &survey, LineColors colors, MapLegend *legend) {
  QHash<QString, LineLook> looks;
  QVector<const SurveyItem *> files;
  filesOf(survey, &files);
  *legend = {};
  for (const SurveyItem *f : files)
    looks[f->path].note = f->note;
  const QVector<QColor> viridis = {QColor(68, 1, 84), QColor(59, 82, 139), QColor(33, 145, 140), QColor(94, 201, 98), QColor(253, 231, 37)};
  const QColor unknown(125, 130, 135);
  bool any_unknown = false;
  auto leave = [&](const SurveyItem *f) {
    looks[f->path].color = unknown;
    looks[f->path].about = "not known";
    any_unknown = true;
  };
  if (colors == LineColors::State) {
    legend->title = "State";
    const QVector<QPair<QColor, QString>> kinds = {{QColor(30, 140, 60), "processed"}, {QColor(250, 170, 0), "to process"}, {QColor(205, 70, 0), "out of date"}, {QColor(70, 110, 190), "not processed"}};
    bool used[4] = {};
    for (const SurveyItem *f : files) {
      const int k = f->state == FileState::Processed ? 0 : f->state == FileState::Edited ? 1 : f->state == FileState::Outdated ? 2 : 3;
      used[k] = true;
      looks[f->path].color = kinds[k].first;
      looks[f->path].about = stateName(f->state);
    }
    for (int k = 0; k < 4; k++)
      if (used[k])
        legend->entries << kinds[k];
  }
  else if (colors == LineColors::Day) {
    legend->title = "Day (UTC)";
    QList<QDate> days;
    for (const SurveyItem *f : files)
      if (f->start.isValid() && !days.contains(f->start.date()))
        days << f->start.date();
    std::sort(days.begin(), days.end());
    const QVector<QColor> few = {QColor(0, 114, 178), QColor(230, 159, 0), QColor(0, 158, 115), QColor(204, 121, 167), QColor(86, 180, 233), QColor(213, 94, 0), QColor(240, 228, 66)};
    const bool list = days.size() <= few.size();
    for (const SurveyItem *f : files) {
      const qsizetype d = f->start.isValid() ? days.indexOf(f->start.date()) : -1;
      if (d < 0) {
        leave(f);
        continue;
      }
      looks[f->path].color = list ? few[d] : mixed(viridis, double(d) / (days.size() - 1));
      looks[f->path].about = days[d].toString("yyyy-MM-dd");
    }
    if (list)
      for (int d = 0; d < days.size(); d++)
        legend->entries << qMakePair(few[d], days[d].toString("yyyy-MM-dd"));
    else {
      legend->ramp = viridis;
      legend->low = days.first().toString("yyyy-MM-dd");
      legend->high = days.last().toString("yyyy-MM-dd");
    }
  }
  else if (colors == LineColors::Depth || colors == LineColors::Flagged) {
    const bool depth = colors == LineColors::Depth;
    legend->title = depth ? "Depth in m" : "Flagged beams";
    QVector<double> values;
    for (const SurveyItem *f : files)
      if (const double v = depth ? f->depth : f->flagged; v >= 0)
        values << v;
    std::sort(values.begin(), values.end());
    double low = depth ? values.value(0) : 0, high = values.isEmpty() ? 0 : values.last();
    /* one bad file does not take the colours from the others */
    const double most = values.isEmpty() ? 0 : values[(values.size() - 1) * 95 / 100];
    const bool cut = !depth && most >= 1 && high > 2 * most;
    if (cut)
      high = most;
    if (!depth)
      high = qMax(high, 1.0);
    const QVector<QColor> ramp = depth ? QVector<QColor>(viridis.rbegin(), viridis.rend()) : QVector<QColor>{QColor(255, 235, 150), QColor(253, 141, 60), QColor(220, 30, 30), QColor(100, 0, 40)};
    for (const SurveyItem *f : files) {
      const double v = depth ? f->depth : f->flagged;
      if (v < 0) {
        leave(f);
        continue;
      }
      looks[f->path].color = mixed(ramp, high > low ? (v - low) / (high - low) : 0);
      looks[f->path].about = depth ? QString("about %1 m deep").arg(v, 0, 'f', 0) : QString("%1 % flagged").arg(v, 0, 'f', 1);
    }
    if (!values.isEmpty()) {
      legend->ramp = ramp;
      legend->low = depth ? QString::number(low, 'f', 0) : QString("0 %");
      legend->high = depth ? QString::number(high, 'f', 0) : QString("%1 %%2").arg(high, 0, 'f', high < 10 ? 1 : 0).arg(cut ? " or more" : "");
    }
  }
  if (any_unknown)
    legend->entries << qMakePair(unknown, QString("not known"));
  return looks;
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

void MapView::setLooks(const QHash<QString, LineLook> &looks, const MapLegend &legend) {
  looks_ = looks;
  legend_ = legend;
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
      const QString number = QString::number(v, 'f', std::abs(v) < 100 ? 2 : 1);
      text += layers_[i].difference ? (std::isinf(v) ? QString("  only in one of the grids") : "  changed by " + (v > 0 ? '+' + number : number)) : "  " + number;
      break;
    }
  const QString line = lineAt(at);
  setCursor(line.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
  if (!line.isEmpty())
  {
    const LineLook look = looks_.value(line);
    text += "  " + QFileInfo(line).fileName() + (look.about.isEmpty() ? QString() : ", " + look.about) + (look.note.isEmpty() ? QString() : ": " + look.note);
    setToolTip(look.note);
  }
  else
    setToolTip({});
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

  /* off, on, selected: the later ones are drawn on top. Those that are off have no colour. */
  const bool colored = !legend_.isEmpty();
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
      const LineLook look = looks_.value(l.path);
      const bool own = colored && l.on && look.color.isValid();
      const QColor color = own ? look.color : chosen ? QColor(225, 60, 0) : l.on ? QColor(20, 25, 35) : QColor(110, 115, 120);
      const qreal width = chosen ? 3.2 : own ? 2.6 : l.on ? 1.6 : 1.2;
      if (own && chosen) { // it keeps its colour, between two edges
        p.setPen(QPen(QColor(255, 255, 255, 240), width + 7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(s);
      }
      p.setPen(QPen(own ? QColor(20, 25, 35, 210) : QColor(255, 255, 255, chosen ? 230 : 150), width + (own && !chosen ? 1.6 : 2.4), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
  for (const Line &l : lines_) // a small sheet of paper in the middle of a line with a note
    if (!l.points.isEmpty() && !looks_.value(l.path).note.isEmpty()) {
      const QPointF at = toScreen(l.points[l.points.size() / 2]);
      p.setPen(QPen(QColor(60, 50, 20), 1.2));
      p.setBrush(QColor(255, 240, 130));
      p.drawRect(QRectF(at - QPointF(4.5, 5.5), QSizeF(9, 11)));
      for (const double y : {-2.0, 0.5, 3.0})
        p.drawLine(at + QPointF(-2.5, y), at + QPointF(2.5, y));
      p.setBrush(Qt::NoBrush);
    }

  double bottom = height() - 10.0;
  if (layers_[1].difference && !layers_[1].image.isNull()) {
    const MapLayer &l = layers_[1];
    MapLegend changes;
    changes.title = l.compared;
    changes.ramp = changeRamp();
    const int decimals = l.high < 1 ? 2 : l.high < 100 ? 1 : 0;
    changes.low = QString::number(l.low, 'f', decimals);
    changes.high = '+' + QString::number(l.high, 'f', decimals);
    if (std::any_of(l.values.begin(), l.values.end(), [](float v) { return std::isinf(v); }))
      changes.entries << qMakePair(kOnlyOne, QString("only in one"));
    drawLegend(&p, changes, &bottom);
  }
  drawLegend(&p, legend_, &bottom);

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

/* in the left corner; the next one goes above it */
void MapView::drawLegend(QPainter *p, const MapLegend &g, double *bottom) const {
  if (g.isEmpty())
    return;
  const QFontMetrics m = p->fontMetrics();
  const double line = m.height() + 1, ramp = qMax(90, m.horizontalAdvance(g.low + g.high) + 14);
  double width = m.horizontalAdvance(g.title);
  for (const auto &e : g.entries)
    width = qMax(width, 18.0 + m.horizontalAdvance(e.second));
  if (!g.ramp.isEmpty())
    width = qMax(width, ramp);
  const double height = line * (1 + g.entries.size()) + (g.ramp.isEmpty() ? 0 : line + 12) + 8;
  const QRectF box(8, *bottom - height, width + 12, height);
  *bottom = box.top() - 6;
  p->fillRect(box, QColor(255, 255, 255, 215));
  const QColor ink(40, 45, 50);
  p->setPen(ink);
  double y = box.top() + 4;
  const double x = box.left() + 6;
  p->drawText(QRectF(x, y, width, line), Qt::AlignLeft | Qt::AlignVCenter, g.title);
  y += line;
  if (!g.ramp.isEmpty()) {
    QLinearGradient colors(x, 0, x + width, 0);
    for (int i = 0; i < g.ramp.size(); i++)
      colors.setColorAt(double(i) / (g.ramp.size() - 1), g.ramp[i]);
    p->fillRect(QRectF(x, y + 2, width, 8), colors);
    y += 12;
    p->drawText(QRectF(x, y, width, line), Qt::AlignLeft | Qt::AlignVCenter, g.low);
    p->drawText(QRectF(x, y, width, line), Qt::AlignRight | Qt::AlignVCenter, g.high);
    y += line;
  }
  for (const auto &e : g.entries) {
    p->fillRect(QRectF(x, y + line / 2 - 3, 13, 6), e.first);
    p->drawText(QRectF(x + 18, y, width, line), Qt::AlignLeft | Qt::AlignVCenter, e.second);
    y += line;
  }
}

MapPanel::MapPanel(QWidget *parent) : QWidget(parent), temporary_(new QTemporaryDir) {
  view_ = new MapView;
  grid_ = new QComboBox;
  grid_->setAccessibleName("Grid");
  grid_->setToolTip("A grid that the script made: depths in the colours Haxby, amplitude and sidescan from black (low) to white (high)");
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
  colors_ = new QComboBox;
  colors_->setAccessibleName("Colours of the lines");
  colors_->setToolTip("What the colour of a line tells: depth and flagged beams are from the statistics (.inf) of the files");
  colors_->addItems({"one colour", "by state", "by day", "by depth", "by flagged beams"});
  compare_ = new QComboBox;
  compare_->setAccessibleName("Compare with");
  compare_->setToolTip("Shows the grid minus another one: red where the grid is larger, blue where it is smaller.\n"
                       "The other one may be from an earlier run, or the same grid as it was before the last run that made it.");
  compare_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  save_ = new QPushButton("Save Difference...");
  save_->setToolTip("Writes the difference of the whole grids, with all their cells, as a new grid. It is then in Results too.");
  compare_row_ = new QWidget;
  auto *third = new QHBoxLayout(compare_row_);
  third->setContentsMargins(0, 0, 0, 0);
  third->addWidget(new QLabel("Compare with:"));
  third->addWidget(compare_, 1);
  third->addWidget(save_);
  greys_ = new QComboBox;
  greys_->setAccessibleName("Greys of the grid");
  greys_->addItems({"even", "equalized"});
  greys_->setToolTip("Amplitude and sidescan, from black for the lowest to white for the highest value of the grid.\n"
                     "even: the same step of grey for each dB. equalized: each grey for as many cells, which shows more where most values are.");
  greys_label_ = new QLabel("Greys:");
  auto *second = new QHBoxLayout;
  second->addWidget(new QLabel("Lines:"));
  second->addWidget(colors_);
  second->addWidget(greys_label_);
  second->addWidget(greys_);
  second->addStretch();
  auto *below = new QHBoxLayout;
  below->addWidget(position_, 1);
  below->addWidget(fit);
  below->addWidget(open_);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->addLayout(top);
  layout->addLayout(second);
  layout->addWidget(compare_row_);
  layout->addWidget(view_, 1);
  layout->addWidget(status_);
  layout->addLayout(below);
  greys_label_->hide();
  greys_->hide();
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
    message_.clear();
    open_->setEnabled(!gridShown().isEmpty());
    updateChoices();
    askLayer(1);
  });
  connect(colors_, &QComboBox::activated, this, [this](int i) {
    colorLines();
    emit lineColorsChanged(LineColors(i));
  });
  connect(greys_, &QComboBox::activated, this, [this](int i) {
    askLayer(1);
    emit equalizedChanged(i == 1);
  });
  connect(compare_, &QComboBox::activated, this, [this] {
    message_.clear();
    updateChoices();
    askLayer(1);
    tell();
  });
  connect(save_, &QPushButton::clicked, this, &MapPanel::askDifference);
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

void MapPanel::setLineColors(LineColors colors) {
  colors_->setCurrentIndex(int(colors));
  colorLines();
}

void MapPanel::setEqualized(bool on) {
  greys_->setCurrentIndex(on);
  askLayers();
  emit equalizedChanged(on);
}

void MapPanel::colorLines() {
  MapLegend legend;
  const QHash<QString, LineLook> looks = lineLooks(survey_, LineColors(colors_->currentIndex()), &legend);
  view_->setLooks(looks, legend);
}

static const char *const kLastRun = "before"; // no path

bool MapPanel::lastRun() const { return compare_->currentData().toString() == kLastRun; }

QString MapPanel::other() const { return lastRun() ? before_.value(gridShown()) : compare_->currentData().toString(); }

bool MapPanel::choose(const QString &compared) {
  const int i = compare_->findData(compared);
  if (i < 0)
    return false;
  compare_->setCurrentIndex(i);
  message_.clear();
  updateChoices();
  askLayer(1);
  tell();
  return true;
}

void MapPanel::showChanges(bool on) { choose(on ? QString(kLastRun) : QString()); }

void MapPanel::compareWith(const QString &grid) { choose(grid); }

/* what the grid can be compared with */
void MapPanel::updateChoices() {
  const QString grid = gridShown(), chosen = compare_->currentData().toString();
  QVector<QPair<QString, QString>> list = {{"nothing", ""}, {"itself before the last run", kLastRun}};
  for (int i = 1; i < grid_->count(); i++)
    if (grid_->itemData(i).toString() != grid)
      list << qMakePair(grid_->itemText(i), grid_->itemData(i).toString());
  bool same = compare_->count() == list.size();
  for (int i = 0; same && i < list.size(); i++)
    same = compare_->itemText(i) == list[i].first && compare_->itemData(i).toString() == list[i].second;
  if (!same) {
    compare_->clear();
    for (const auto &c : std::as_const(list)) {
      compare_->addItem(c.first, c.second);
      compare_->setItemData(compare_->count() - 1, c.second == kLastRun ? QString() : c.second, Qt::ToolTipRole);
    }
    compare_->setCurrentIndex(qMax(0, compare_->findData(chosen)));
  }
  compare_row_->setVisible(!grid.isEmpty() && (list.size() > 2 || before_.contains(grid) || compare_->currentIndex() > 0));
  save_->setEnabled(!other().isEmpty());
}

void MapPanel::say(const QString &message) {
  message_ = message;
  tell();
}

void MapPanel::askDifference() {
  const QString grid = gridShown(), compared = other();
  if (compared.isEmpty())
    return;
  const QString name = QFileInfo(grid).completeBaseName() + (lastRun() ? QString("_changes") : "_minus_" + QFileInfo(compared).completeBaseName()) + ".grd";
  const QString file = QFileDialog::getSaveFileName(this, "Save Difference", QFileInfo(grid).path() + '/' + name, "Grids (*.grd *.nc)");
  if (!file.isEmpty())
    saveDifferenceTo(QFileInfo(file).suffix().isEmpty() ? file + ".grd" : file);
}

void MapPanel::saveDifferenceTo(const QString &file) {
  const QString grid = gridShown(), compared = other(), temporary = temporary_->path();
  const QString path = QFileInfo(file).absoluteFilePath();
  if (compared.isEmpty())
    return;
  if (grid_->findData(path) > 0 && !notes_.contains(path)) {
    say(QFileInfo(path).fileName() + " is a grid that the script makes. Choose another name for the difference.");
    return;
  }
  if (path == grid || path == compared) {
    say("The difference cannot take the place of one of the two grids. Choose another name.");
    return;
  }
  const QString made = QFileInfo(grid).fileName() + " minus " + (lastRun() ? "the one before its last run" : QFileInfo(compared).fileName());
  say("Saving " + QFileInfo(path).fileName() + "...");
  save_->setEnabled(false);
  waiting_++;
  pool_.start([this, grid, compared, path, temporary, made] {
    QString error;
    const bool ok = saveDifference(grid, compared, path, temporary, cancel_, &error);
    if (cancel_)
      return;
    QMetaObject::invokeMethod(this, [this, ok, error, path, made] {
      waiting_--;
      updateChoices();
      if (ok)
        emit differenceSaved(path, made);
      say(ok ? "Saved " + QFileInfo(path).fileName() + ": " + made + '.' : "The difference was not saved: " + error + '.');
    }, Qt::QueuedConnection);
  });
}

void MapPanel::setSurvey(const SurveyItem &survey, const QSet<QString> &off) {
  survey_ = survey;
  colorLines();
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

void MapPanel::setGrids(const QStringList &grids, const QHash<QString, QString> &earlier, const QHash<QString, QString> &notes) {
  before_ = earlier;
  const bool renamed = notes_ != notes;
  notes_ = notes;
  const QString before = gridShown();
  const QString wanted = wanted_grid_;
  if (!grids.isEmpty())
    wanted_grid_.clear();
  const bool none = grid_->count() > 0 && grid_->currentIndex() == 0 && grid_->count() > 1; // chosen by hand
  QStringList now;
  for (int i = 1; i < grid_->count(); i++)
    now << grid_->itemData(i).toString();
  QString fresh; // the script made it since
  QHash<QString, qint64> times;
  for (const QString &g : grids)
    if (!notes.contains(g)) {
      times[g] = QFileInfo(g).lastModified().toMSecsSinceEpoch();
      if (fresh.isEmpty() && !now.isEmpty() && notes.contains(before) && times[g] != times_.value(g, now.contains(g) ? times[g] : 0))
        fresh = g;
    }
  times_ = times;
  if (now != grids || renamed || !fresh.isEmpty() || grid_->count() == 0) {
    grid_->clear();
    grid_->addItem("none");
    for (const QString &g : grids) {
      grid_->addItem(QFileInfo(g).fileName() + (notes.contains(g) ? " (" + notes[g] + ')' : QString()), g);
      grid_->setItemData(grid_->count() - 1, g, Qt::ToolTipRole);
    }
    const int same = grid_->findData(!none && !fresh.isEmpty() ? fresh : before);
    grid_->setCurrentIndex(same > 0 ? same : none || grids.isEmpty() ? 0 : 1);
  }
  if (const int i = wanted.isEmpty() ? -1 : grid_->findData(wanted); i > 0)
    grid_->setCurrentIndex(i);
  open_->setEnabled(!gridShown().isEmpty());
  updateChoices();
  if (isVisible())
    askLayer(1);
}

void MapPanel::showGrid(const QString &grid) {
  wanted_grid_.clear();
  if (const int i = grid_->findData(grid); i > 0)
    grid_->setCurrentIndex(i);
  open_->setEnabled(!gridShown().isEmpty());
  updateChoices();
  if (isVisible())
    askLayer(1);
}

bool MapPanel::showsFirst() const { return wanted_grid_.isEmpty() && grid_->currentIndex() == (grid_->count() > 1 ? 1 : 0); }

QString MapPanel::gridShown() const { return wanted_grid_.isEmpty() ? grid_->currentData().toString() : wanted_grid_; }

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
  const QString grid = which ? gridShown() : background_, before = which ? other() : QString();
  const QString version = before.isEmpty() ? QString() : before + QString::number(QFileInfo(before).lastModified().toMSecsSinceEpoch());
  const QRectF s = view_->shownArea();
  const QString asked = grid.isEmpty() ? QString() : QString("%1 %2 %3 %4 %5 %6 %7 %8").arg(grid).arg(QFileInfo(grid).lastModified().toMSecsSinceEpoch())
                                                         .arg(s.left(), 0, 'g', 12).arg(s.top(), 0, 'g', 12).arg(s.width(), 0, 'g', 12).arg(s.height(), 0, 'g', 12).arg(view_->width()).arg(view_->height()) + version + (which && greys_->currentIndex() ? " equalized" : "");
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
  const QString stamp = grid + QString::number(info.lastModified().toMSecsSinceEpoch()) + version;
  if (ranges_[which].stamp != stamp)
    ranges_[which] = {stamp, 0, 0, {}};
  QRectF area = view_->shownArea();
  if (!area.isEmpty()) // a little more, for the next move
    area.adjust(-area.width() * 0.25, -area.height() * 0.25, area.width() * 0.25, area.height() * 0.25);
  area.setTop(qMax(-90.0, area.top()));
  area.setBottom(qMin(90.0, area.bottom()));
  const QSize pixels = view_->size() * 1.5 * view_->devicePixelRatioF();
  const Range range = ranges_[which];
  const QString temporary = temporary_->path();
  const MapColors colors = !which ? MapColors::Grey : greys_->currentIndex() ? MapColors::Equalized : MapColors::Haxby;
  const QString compared = lastRun() ? "New minus before" : "Minus " + QFileInfo(before).completeBaseName();
  waiting_++;
  pool_.start([this, which, number, compared, grid, before, area, pixels, range, temporary, colors] {
    MapLayer l;
    if (!cancel_ && number == numbers_[which]) // else a newer one follows
      l = makeLayer(grid, area, pixels, colors, range.low, range.high, temporary, cancel_, before, range.steps);
    l.compared = compared;
    if (cancel_)
      return;
    QMetaObject::invokeMethod(this, [this, which, number, l] {
      waiting_--;
      if (number != numbers_[which])
        return;
      if (l.error.isEmpty()) {
        ranges_[which].low = l.low;
        ranges_[which].high = l.high;
        if (!l.steps.isEmpty())
          ranges_[which].steps = l.steps;
      }
      view_->setLayer(which, l);
      tell();
    }, Qt::QueuedConnection);
  });
}

void MapPanel::tell() {
  const bool greys = view_->layer(1).backscatter && !view_->layer(1).difference;
  greys_label_->setVisible(greys);
  greys_->setVisible(greys);
  QStringList t;
  if (!message_.isEmpty())
    t << message_;
  if (without_ > 0)
    t << QString("%1 of %2 files have no navigation (.fnv); \"mbdatalist -I datalist.mb-1 -O\" makes it.").arg(without_).arg(files_.size());
  for (int i : {1, 0})
    if (const QString e = view_->layer(i).error; !e.isEmpty())
      t << QFileInfo(i ? gridShown() : background_).fileName() + ": " + e + ".";
  if (const MapLayer &l = view_->layer(1); compare_->currentIndex() > 0 && !gridShown().isEmpty()) {
    if (other().isEmpty())
      t << "No earlier version of this grid is kept yet: the grid itself is shown. The next run that makes it keeps one.";
    else if (l.difference && std::none_of(l.values.begin(), l.values.end(), [](float v) { return std::isinf(v) || (!std::isnan(v) && v != 0); }))
      t << (lastRun() ? "The last run changed nothing in the part that is shown." : "The two grids are the same in the part that is shown.");
  }
  status_->setText(t.join('\n'));
  status_->setVisible(!t.isEmpty());
}

} // namespace hub
