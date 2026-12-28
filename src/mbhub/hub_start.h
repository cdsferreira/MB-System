/*--------------------------------------------------------------------
 *    The MB-system:  hub_template.h  26/12/2026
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
/* The page of a window without a script: a data folder with the workflows that fit it, and the
 * scripts used before. */
#ifndef HUB_START_H_
#define HUB_START_H_

#include <atomic>

#include <QThreadPool>
#include <QWidget>

#include "hub_folder.h"

class QLabel;
class QListWidget;
class QPushButton;
class QVBoxLayout;

namespace hub {

class StartPage : public QWidget {
  Q_OBJECT
public:
  explicit StartPage(QWidget *parent = nullptr);
  ~StartPage() override;
  void setFolder(const QString &folder); // looks at it in another thread
  static QString firstFolder(); // where the choice of a folder begins
  void refresh();                        // looks again
  const DataFolder &folder() const { return folder_; }
  const QVector<Offer> &offers() const { return offers_; }
  bool isLooking() const { return looking_; }
  void setRecent(const QStringList &scripts); // those that are not there are left out
  void setOpenScript(const QString &name);    // to go back to; empty: none

signals:
  void offerWanted(int index);
  void scriptWanted(const QString &path); // empty: ask which one
  void emptyWanted();
  void backWanted();
  void looked();

private:
  void show(const DataFolder &folder);

  DataFolder folder_;
  QVector<Offer> offers_;
  QThreadPool pool_;
  std::atomic<bool> cancel_{false};
  int turn_ = 0;
  bool looking_ = false;
  QLabel *path_, *found_, *hint_;
  QPushButton *back_;
  QWidget *results_ = nullptr; // the buttons for this folder
  QVBoxLayout *column_;
  QListWidget *recent_;
  QLabel *no_recent_;
};

} // namespace hub

#endif
