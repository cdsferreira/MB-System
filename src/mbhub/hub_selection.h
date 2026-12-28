/*--------------------------------------------------------------------
 *    The MB-system:  hub_selection.h  27/12/2026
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
/* The script for a run on the files of a survey that are switched on. */
#ifndef HUB_SELECTION_H_
#define HUB_SELECTION_H_

#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "hub_files.h"
#include "hub_workflow.h"

namespace hub {

/* The same steps, but datalists of the files that are on, and results under names of their own:
 * map_selection.grd for map.grd. Steps that need all files of a survey stay as they are.
 * current: steps that are up to date for all files. Those that need all files or only change the
 * swath files are left out then, if no step of the run changes what they read. Once more would make
 * the steps after them out of date, and mbpreprocess gives other first pings without the file before. */
struct Selection {
  QString text;       // with as many steps as before
  QVector<int> steps; // to run: without those whose results could replace the ones of all files
  QVector<QPair<QString, QString>> datalists; // to write: name in the folder, text
  QStringList notes;
  QString error; // not possible, and why
  bool ok() const { return error.isEmpty(); }
};
Selection selectFiles(const Workflow &workflow, const QVector<int> &steps, const SurveyItem &survey, const QSet<QString> &off, const QString &folder,
                      const QSet<int> &current = {});
bool writeDatalists(const Selection &selection, const QString &folder, QString *error);

/* The same step with other datalists, for versions of MB-System that leave out files with a blank in
 * their path; the names of its results stay. No text: not possible, or it uses no datalist. */
struct ReadableStep {
  QString text;
  QVector<QPair<QString, QString>> datalists; // in the script, and the one that is read
};
ReadableStep readableStep(const Workflow &workflow, int step);
/* writes them as the ones of the script are now; false: not needed, or not possible */
bool writeReadable(const ReadableStep &step, const QString &folder);

/* map.grd -> map_selection.grd; without an ending: map -> map_selection */
QString selectionName(const QString &file);
/* the results of this file from runs on a selection that are there */
QStringList selectionResults(const QString &file);

/* the datalist of a selection inside of the working folder */
QString selectionList(const QString &datalist);

} // namespace hub

#endif
