/*--------------------------------------------------------------------
 *    The MB-system:  hub_tree.h   27/12/2026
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
/* The files of the survey as a tree, with their states and a switch for each. */
#ifndef HUB_TREE_H_
#define HUB_TREE_H_

#include <atomic>

#include <QJsonObject>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

#include "hub_files.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace hub {

class SurveyPanel : public QWidget {
  Q_OBJECT
public:
  explicit SurveyPanel(QWidget *parent = nullptr);
  ~SurveyPanel() override;

  void setFolder(const QString &folder); // the working folder; takes its datalist
  bool setDatalist(const QString &path); // another one, also outside of the folder
  const QString &datalist() const { return datalist_; }
  const SurveyItem &survey() const { return survey_; }

  /* files that are switched off, by their paths */
  const QSet<QString> &off() const { return off_; }
  void switchFiles(const QStringList &files, bool on);
  QStringList filesOn() const;
  /* of the files that are on, and beside it NAMEp.mb-1 for their processed files */
  bool saveDatalist(const QString &path, QString *error) const;
  static QString processedList(const QString &path);

  /* the datalist and what is off, for the file with the layout; paths relative to the folder */
  QJsonObject state() const;
  void restore(const QJsonObject &state);

  void selectFiles(const QStringList &files); // marks them and brings the first one into view
  QStringList selectedFiles() const;          // also those in a selected folder or datalist
  void readFor(QWidget *other) { other_ = other; } // also reads while this one is in view
  void showMenuFor(const QPoint &global);          // for the selected files
  bool setNote(const QStringList &files, const QString &note, QString *error);
  void setRunning(bool on);                   // looks again every few seconds
  bool isBusy() const { return busy_; }
  QTreeWidget *tree() const { return tree_; } // its one top item is the datalist of the survey

public slots:
  void refresh(); // reads the files again, if the panel is in view

signals:
  void switched(); // a file on or off, or another datalist
  void filesSelected(const QStringList &files);
  void surveyRead();
  void editWanted(const QStringList &files, const QString &program); // such as mbeditviz-qt
  void zoomWanted(const QStringList &files); // on a map

protected:
  void showEvent(QShowEvent *event) override;

private:
  void showSurvey(const SurveyItem &survey); // a new or changed survey
  void fill(QTreeWidgetItem *item, const SurveyItem &survey);
  void checked(QTreeWidgetItem *item);
  void updateCounts();
  void filter();
  void chooseDatalist(int index);
  void listDatalists();
  void askSave();
  void askNote(const QStringList &files);
  QString inFolder(const QString &path) const; // relative if it is inside

  QComboBox *lists_;
  QLineEdit *find_;
  QTreeWidget *tree_;
  QLabel *count_;
  QPushButton *on_, *off_button_, *zoom_, *save_;
  QWidget *other_ = nullptr;
  QString folder_, datalist_;
  bool by_itself_ = false; // the datalist was not chosen by a person: a better one takes its place
  SurveyItem survey_;
  QSet<QString> off_;
  bool busy_ = false, again_ = false, filling_ = false, old_ = true; // old_: to be read when it is shown
  int number_ = 0; // of the reading: results of an earlier one do not count
  QTimer timer_;
  std::atomic<bool> cancel_{false};
  QThreadPool pool_;
};

} // namespace hub

#endif
