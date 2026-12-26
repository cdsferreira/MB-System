/*--------------------------------------------------------------------
 *    The MB-system:  hub_survey.h  26/12/2026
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
/* The same script for the data of another survey, in another folder. */
#ifndef HUB_SURVEY_H_
#define HUB_SURVEY_H_

#include <QDialog>
#include <QHash>

#include "hub_workflow.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;

namespace hub {

struct SurveyPlan {
  QStringList files;     // the script reads them, no step makes them, and only the old folder has them
  QStringList warnings;  // what the new folder lacks
  bool names_old_folder = false; // the script holds its full path
};
SurveyPlan planSurvey(const Workflow &workflow, const QString &old_folder, const QString &new_folder);

struct SurveyCopy {
  QString folder, name;          // the new folder, the name of the new script
  QHash<int, QString> settings;  // new values by place in Workflow::settings()
  QStringList files;             // to copy, relative to the old folder
  bool replace_folder = true;    // the full path of the old folder in the script
};
/* Writes the script, its node positions and the files. Nothing that is there is replaced. */
bool createSurvey(const Workflow &workflow, const Catalog &catalog, const QString &old_folder, bool executable, const SurveyCopy &copy, QString *error);

class SurveyDialog : public QDialog {
  Q_OBJECT
public:
  SurveyDialog(const Workflow &workflow, const Catalog &catalog, const QString &old_folder, const QString &script, QWidget *parent = nullptr);
  void setFolder(const QString &folder);
  QString script() const { return created_; } // the new one, after accept()
  void accept() override;

private:
  void look();
  const Workflow &workflow_;
  const Catalog &catalog_;
  QString old_folder_, old_script_, created_;
  QLineEdit *folder_, *name_;
  QTreeWidget *settings_;
  QListWidget *files_;
  QLabel *files_label_, *warnings_;
  QCheckBox *paths_;
  QPushButton *create_;
};

} // namespace hub

#endif
