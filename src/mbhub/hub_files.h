/*--------------------------------------------------------------------
 *    The MB-system:  hub_files.h  27/12/2026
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
/* The files of a survey: what a datalist names, and how far each swath file is processed. */
#ifndef HUB_FILES_H_
#define HUB_FILES_H_

#include <atomic>

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>

namespace hub {

/* one line of a datalist */
struct ListEntry {
  enum class Use { Unset, Processed, Raw }; // $PROCESSED, $RAW, or P: and R: before the name
  QString path;       // absolute
  int format = 0;     // 0: not given and not in the name
  double weight = -1; // -1: not given
  bool is_list = false, there = false, local_weight = true;
  Use use = Use::Unset;
};
/* by the rules of MBIO (mb_datalist_scan), but with the files that are not there */
QVector<ListEntry> readDatalist(const QString &file);

enum class FileState {
  Missing,      // named in the datalist, but not there or empty
  Raw,          // as it came from the sonar, without a preprocessed file beside it
  Preprocessed, // a raw file with a preprocessed one beside it
  Unprocessed,  // neither edited nor processed
  Edited,       // has edits or parameters, but no processed file
  Outdated,     // processed, but edits or parameters are newer
  Processed
};
QString stateName(FileState state);

/* a datalist, a folder with files, or a swath file */
struct SurveyItem {
  enum class Kind { List, Folder, File };
  Kind kind = Kind::File;
  QString path, name; // name: as seen from the item above
  ListEntry::Use use = ListEntry::Use::Unset;
  int format = 0;
  double weight = -1;
  QVector<SurveyItem> items; // of a list or folder
  /* files */
  FileState state = FileState::Missing;
  bool locked = false;
  QString why;          // more about the state
  QDateTime start;      // from the statistics (.inf)
  double flagged = -1;  // beams in percent; -1: not known
  double depth = -1;    // metres below the sonar's track, mean of start and end; -1: not known
  QString note;         // of the person
};

/* the swath files of a survey that are locked */
QStringList lockedFiles(const SurveyItem &survey);
/* Short notes on swath files, in a text file beside the datalist: a path, relative to the folder of
 * the datalist, a tab and the note in each line. */
QString notesFile(const QString &datalist);
QHash<QString, QString> readNotes(const QString &datalist); // by absolute path
/* the same note for these files; empty: none. Keeps the lines of other files. */
bool writeNote(const QString &datalist, const QStringList &files, const QString &note, QString *error);
void fillNotes(SurveyItem *survey, const QHash<QString, QString> &notes);
/* The datalist with all that it names. Looks at every file: not for the thread of the window. */
/* states false: only whether the files are there, which is much faster on a slow disk */
SurveyItem readSurvey(const QString &datalist, const std::atomic<bool> *cancel = nullptr, bool states = true);

struct SurveyCount {
  int files = 0, on = 0, locked = 0, states[7] = {}; // states: of FileState
};
/* off: the paths of the files that are switched off */
SurveyCount countFiles(const SurveyItem &item, const QSet<QString> &off);
/* A datalist with the files that are on, for a file in this folder. */
QString datalistText(const SurveyItem &survey, const QSet<QString> &off, const QString &folder);
/* the datalists in a folder, the one that is probably the survey first */
QStringList findDatalists(const QString &folder);

} // namespace hub

#endif
