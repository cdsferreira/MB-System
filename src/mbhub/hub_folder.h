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
/* What a folder with data holds, and which templates can start with it: for the start page. */
#ifndef HUB_FOLDER_H_
#define HUB_FOLDER_H_

#include <atomic>

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include "hub_template.h"

namespace hub {

/* files with the same ending */
struct FileKind {
  QString suffix; // as written, with the dot
  int count = 0;
  QString first; // name of the first one
  bool p = false; // a name has a p before the ending, as those that mbprocess gives
};

struct DataFolder {
  QString path;
  bool there = false;
  QVector<FileKind> raw;  // files as they come from the sonar, the most frequent ending first
  FileKind preprocessed;  // files .mbNN, without those that mbprocess made
  bool processed = false; // there are some that mbprocess made
  QString datalist;       // the one that is probably the survey; empty: none
  int listed = 0;         // swath files in it
  bool lists_raw = false; // it names files as they come from the sonar
  bool lists_processed = false; // there is a datalist of the processed files too
  QVector<FileKind> below; // folders inside with such files: suffix is the name of the folder
};
/* Reads the names in the folder, in those inside of it, and the datalist: not for the thread of the window. */
DataFolder lookAtFolder(const QString &path, const std::atomic<bool> *cancel = nullptr);
/* in words, for example "14 .all files (Kongsberg)"; one line for each kind */
QStringList describe(const DataFolder &folder);

/* a template that can start with the files of a folder */
struct Offer {
  Template form;
  QHash<QString, QString> values;
  QString first_step; // goes before the template: makes the datalist, if there is none
  QString about;      // on which files
  bool p = false;     // the names end in p: mbm_makedatalist -P would leave them out
};
QVector<Offer> findOffers(const DataFolder &folder, const QVector<Template> &templates);
/* the script with the first step in it */
QString offeredScript(const Offer &offer, const QString &filled);

} // namespace hub

#endif
