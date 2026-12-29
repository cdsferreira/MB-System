/*--------------------------------------------------------------------
 *    The MB-system:  hub_map.h   27/12/2026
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
/* A map of the survey: navigation of the swath files over grids. */
#ifndef HUB_MAP_H_
#define HUB_MAP_H_

#include <atomic>

#include <QHash>
#include <QImage>
#include <QPolygonF>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

#include "hub_files.h"

class QComboBox;
class QLabel;
class QPushButton;
class QRubberBand;
class QTemporaryDir;

namespace hub {

/* the positions in a navigation file (.fnv): x longitude, y latitude; at most about 600, over all of it */
QPolygonF readNavigation(const QString &fnv);
/* the .fnv file of a swath file: that of its processed file if there is one; empty: none */
QString navigationOf(const QString &swath);

/* a part of a grid, made for a view of this size */
struct MapLayer {
  QImage image;
  QRectF area;           // left, top: smallest longitude and latitude
  QRectF whole;          // of the grid that it was cut from, also if the area is outside of it
  QVector<float> values; // rows from the north
  int columns = 0, rows = 0;
  double low = 0, high = 0; // of the colours
  QString error;            // why there is none
  QString compared;         // the title of its colours if it is a difference
  bool difference = false;  // values: new minus before; infinite: only one of the grids has one
  bool backscatter = false; // a grid of amplitude or sidescan
  QVector<float> steps;     // of the equalized colours: about as many cells of the grid are between each two
  bool contains(QPointF at) const { return area.contains(at) && columns > 0 && rows > 0; }
  float valueAt(QPointF at) const;
};
/* Haxby and Equalized: a grid of backscatter goes from black, low, to white, high; with Equalized
 * each grey has about as many cells as the others. */
enum class MapColors { Grey, Haxby, Equalized };
/* Cuts the area out of a grid in longitude and latitude with GMT and waits for that: not for the
 * thread of the window. low >= high: the colours cover the values in the area (Grey) or in the
 * whole grid (Haxby, Equalized). An empty area: all of the grid.
 * before: an earlier version of the grid; gives what changed since, in blue, white and red.
 * steps: from an earlier layer of the same grid, else they are made if needed. */
MapLayer makeLayer(const QString &grid, QRectF area, QSize pixels, MapColors colors, double low, double high, const QString &temporary, const std::atomic<bool> &cancel, const QString &before = {}, const QVector<float> &steps = {});
/* Writes the grid minus the other one, where both have values, with the cells of the grid. Waits for GMT. */
bool saveDifference(const QString &grid, const QString &other, const QString &file, const QString &temporary, const std::atomic<bool> &cancel, QString *error);
/* All of a grid of amplitude or sidescan in the greys of the map, about this many pixels wide or high; also if it
 * is not in longitude and latitude. Waits for GMT. */
bool greyPictures(const QString &grid, int pixels, const QString &temporary, const std::atomic<bool> &cancel, QImage *even, QImage *equalized, QString *error);

enum class LineColors { One, State, Day, Depth, Flagged };
struct MapLegend {
  QString title;
  QVector<QPair<QColor, QString>> entries;
  QVector<QColor> ramp; // of a scale from low to high, below the entries
  QString low, high;
  bool isEmpty() const { return entries.isEmpty() && ramp.isEmpty(); }
};
/* how the line of a file looks */
struct LineLook {
  QColor color;  // not valid: as without colours
  QString about; // the value behind the colour
  QString note;
};
QHash<QString, LineLook> lineLooks(const SurveyItem &survey, LineColors colors, MapLegend *legend);

/* draws the map; knows nothing of files */
class MapView : public QWidget {
  Q_OBJECT
public:
  struct Line {
    QString path; // of the swath file
    QPolygonF points;
    bool on = true;
  };
  explicit MapView(QWidget *parent = nullptr);
  void setLines(const QVector<Line> &lines);
  const QVector<Line> &lines() const { return lines_; }
  void setSwitchedOff(const QSet<QString> &off);
  void setLooks(const QHash<QString, LineLook> &looks, const MapLegend &legend);
  const MapLegend &legend() const { return legend_; }
  void setSelected(const QStringList &paths);
  QStringList selected() const;
  void setLayer(int which, const MapLayer &layer); // 0: background, 1: own grid
  const MapLayer &layer(int which) const { return layers_[which]; }
  void fit(); // all lines and the own grid
  bool zoomTo(const QStringList &paths); // false: these have no navigation
  bool isEmpty() const { return bounds().isEmpty(); }
  QRectF shownArea() const;
  QPointF toScreen(QPointF lonlat) const;
  QPointF toMap(QPointF pixel) const;
  QString lineAt(QPointF pixel) const;
  QSize sizeHint() const override { return {420, 360}; }

signals:
  void moved(); // another area is shown
  void selectionChanged(const QStringList &paths);
  void pointed(const QString &text); // what is under the mouse
  void menuWanted(const QPoint &global);

protected:
  void paintEvent(QPaintEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void mouseDoubleClickEvent(QMouseEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void contextMenuEvent(QContextMenuEvent *event) override;
  void leaveEvent(QEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

private:
  QRectF bounds() const;
  void zoom(double factor, QPointF at);
  void choose(const QStringList &paths, bool more);
  double squeeze() const; // width of a degree of longitude by that of latitude

  void drawLegend(QPainter *p, const MapLegend &legend, double *bottom) const;
  QVector<Line> lines_;
  QHash<QString, LineLook> looks_;
  MapLegend legend_;
  QSet<QString> selected_;
  MapLayer layers_[2];
  QPointF center_;
  double scale_ = 0; // pixels for a degree of latitude; 0: nothing to show
  double middle_ = 0; // latitude for squeeze(): stays while the map is moved
  bool fitted_ = true; // stays so when the size changes
  bool pressed_ = false, dragged_ = false;
  QPointF press_, last_;
  QRubberBand *band_ = nullptr;
};

class MapPanel : public QWidget {
  Q_OBJECT
public:
  explicit MapPanel(QWidget *parent = nullptr);
  ~MapPanel() override;

  void setSurvey(const SurveyItem &survey, const QSet<QString> &off); // navigation is read when it is new
  void setSwitchedOff(const QSet<QString> &off) { view_->setSwitchedOff(off); }
  QString gridShown() const; // empty: none
  void showGrid(const QString &grid); // one of them
  void wantGrid(const QString &grid) { wanted_grid_ = grid; } // shown as soon as it is there
  bool showsFirst() const; // as by itself
  /* Where an earlier version of them is kept, and what to say of those that are not made by the script.
   * If one of these is on the map when the script makes a grid, that grid is shown. */
  void setGrids(const QStringList &grids, const QHash<QString, QString> &before = {}, const QHash<QString, QString> &notes = {});
  void setLineColors(LineColors colors); // chosen in a menu of the window
  LineColors lineColors() const { return line_colors_; }
  void setEqualized(bool on); // the greys of amplitude and sidescan
  void showChanges(bool on); // of the grid, by the last run that made it
  void compareWith(const QString &grid); // one of them; empty: none
  void saveDifferenceTo(const QString &file); // of what is compared
  bool setBackground(const QString &grid); // empty: none
  void zoomTo(const QStringList &files);   // also if their navigation is still to be read
  const QString &background() const { return background_; }
  MapView *view() const { return view_; }
  bool isBusy() const { return waiting_ > 0; }

signals:
  void backgroundChanged(const QString &grid);
  void lineColorsChanged(LineColors colors);
  void equalizedChanged(bool on);
  void menuWanted(const QPoint &global);
  void shown();
  void differenceSaved(const QString &file, const QString &made);

protected:
  void showEvent(QShowEvent *event) override;

private:
  struct Known {
    QString stamp; // date of the file
    QPolygonF points;
  };
  void readLines();
  void askLayers();
  void askLayer(int which);
  void tell();
  void say(const QString &message);
  void chooseBackground();
  void colorLines();
  void updateChoices();
  bool choose(const QString &compared); // false: not there
  void askDifference();
  bool lastRun() const; // compares the grid with itself before
  QString other() const; // to compare with; empty: the grid itself is shown

  MapView *view_;
  QComboBox *grid_, *base_, *greys_, *compare_;
  QWidget *greys_row_;
  LineColors line_colors_ = LineColors::One;
  QString wanted_grid_;
  QWidget *compare_row_;
  QPushButton *save_;
  QString message_; // about a difference; until something else is chosen
  SurveyItem survey_;
  QHash<QString, QString> before_; // earlier versions, by grid
  QHash<QString, QString> notes_;
  QHash<QString, qint64> times_; // of the grids that the script makes
  QPushButton *open_;
  QLabel *status_, *position_;
  QStringList files_, wanted_; // wanted_: to zoom to when the navigation is there
  QSet<QString> off_;
  QHash<QString, Known> known_; // by swath file
  QString background_, first_; // first_: datalist and folder that the view was fitted to
  struct Range {
    QString stamp;
    double low = 0, high = 0;
    QVector<float> steps;
  } ranges_[2];
  int waiting_ = 0, lines_number_ = 0, without_ = 0;
  QString asked_[2]; // the layer that is shown or on its way
  std::atomic<int> numbers_[2] = {{0}, {0}}; // of the last layer asked for
  bool old_ = false; // to be read when it is shown
  QTimer later_;
  QTemporaryDir *temporary_;
  std::atomic<bool> cancel_{false};
  QThreadPool pool_;
};

} // namespace hub

#endif
