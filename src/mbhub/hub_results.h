/*--------------------------------------------------------------------
 *    The MB-system:  hub_results.h  26/12/2026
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
/* Thumbnails of all grids and plots that the steps of the script made. */
#ifndef HUB_RESULTS_H_
#define HUB_RESULTS_H_

#include <atomic>
#include <memory>

#include <QHash>
#include <QImage>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QWidget>

#include "hub_history.h"
#include "hub_runner.h"
#include "hub_workflow.h"

class QLabel;
class QListWidget;
class QListWidgetItem;
class QSlider;
class QStackedWidget;

namespace hub {

/* a grid, a picture, or a plot in one or several formats (x.ps, x.jpg, x.pdf) */
struct ResultFile {
  QStringList paths; // that are there; the first one opens with a double-click
  int node = -1;     // the last step that wrote it; -1: none of this script
  bool selection = false; // of a run on a part of the files
  bool old = false;       // of such a run: what it was made from is newer
  QString made;           // without a step: the command, or the grids of a difference
  bool difference = false;
  QString note() const { return node >= 0 ? QString() : difference ? QString("difference") : QString("earlier run"); }
};
/* those of the steps, then those that only earlier runs made */
QVector<ResultFile> resultsOf(const Workflow &workflow, const QString &folder, const QVector<EarlierResult> &earlier = {});

struct Thumbnail {
  QImage image;
  qreal aspect = 1; // width by height as it should be seen
  QString about;    // range and size; or why there is no picture
  QImage equalized; // of amplitude and sidescan, as the choice Greys of the map
};
/* Draws it with GMT, Ghostscript or Qt and waits for that: not for the thread of the window. */
Thumbnail makeThumbnail(const QStringList &paths, const QString &temporary, const std::atomic<bool> &cancel);

class ResultsPanel : public QWidget {
  Q_OBJECT
public:
  explicit ResultsPanel(QWidget *parent = nullptr);
  ~ResultsPanel() override;
  /* results: the state of each step */
  void refresh(const Workflow &workflow, const QVector<NodeResult> &results, const QString &folder, const QVector<EarlierResult> &earlier = {});
  void selectNode(int node);            // marks what this step made
  void setEqualized(bool on);           // the greys of amplitude and sidescan
  QSlider *sizeSlider() const { return size_; } // for a place outside of the panel
  bool isBusy() const { return waiting_ > 0; }

signals:
  void nodeWanted(int node); // a thumbnail was clicked
  void mapWanted(const QString &grid);
  void filesChanged();       // while a thumbnail was made: refresh() is needed

private:
  struct Known {
    Thumbnail thumbnail;
    bool ready = false;
  };
  void draw(QListWidgetItem *item);
  void resizeItems();
  void redraw();
  void open(const QString &path);
  void showMenu(const QPoint &at);

  QListWidget *list_;
  QLabel *empty_;
  QStackedWidget *stack_;
  QSlider *size_;
  QString folder_;
  QHash<QString, Known> known_; // by the names and dates of the files
  int waiting_ = 0;
  bool equalized_ = false;
  QTemporaryDir temporary_;
  std::atomic<bool> cancel_{false};
  QThreadPool pool_;
};

} // namespace hub

#endif
