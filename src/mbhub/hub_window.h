/*--------------------------------------------------------------------
 *    The MB-system:  hub_window.h  26/12/2026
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
/* The window of the standalone program around the HubWidget. */
#ifndef HUB_WINDOW_H_
#define HUB_WINDOW_H_

#include <QDateTime>
#include <QElapsedTimer>
#include <QMainWindow>

class QDockWidget;

namespace hub {

class HubWidget;

class HubWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit HubWindow(QWidget *parent = nullptr);
  bool open(const QString &path); // shows a message if it fails
  HubWidget *hub() const { return hub_; }
  void watchProgram(const QString &path); // warns when this file is replaced; at first the program itself
  void checkProgram();

protected:
  void closeEvent(QCloseEvent *event) override;
  void changeEvent(QEvent *event) override;
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dropEvent(QDropEvent *event) override;

private:
  bool save(const QString &path);
  bool saveAs();
  void exportImage();
  void useForAnotherSurvey();
  bool mayLeave(); // asks about unsaved positions
  void updateTitle();

  HubWidget *hub_;
  QDockWidget *map_;
  QDockWidget *files_; // the files of the survey, also on another screen
  QElapsedTimer looked_; // for changes of the files
  QString program_;
  QDateTime program_date_;
};

} // namespace hub

#endif
