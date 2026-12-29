/*--------------------------------------------------------------------
 *    The MB-system:  hub_history.h  26/12/2026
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
/* What ran in a folder: the record of each run for people, and which steps are out of date. */
#ifndef HUB_HISTORY_H_
#define HUB_HISTORY_H_

#include <memory>

#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QPair>

#include "hub_runner.h"
#include "hub_workflow.h"

namespace hub {

/* the folder for both, inside of the working folder */
QString recordFolder(const QString &folder);
/* where the Hub keeps this grid as it was before the last run that made it */
QString earlierGrid(const QString &grid, const QString &folder);

/* The swath files of a datalist, as MB-System finds them, or the file itself. */
QStringList swathFiles(const QString &file, bool processed = false);

/* the name that mbprocess gives by itself */
QString processedFile(const QString &file);

/* Older versions of MB-System leave out the files of a datalist with a blank in their path and
 * says nothing. How many the installed one misses, by its mbdatalist; 0: none, or not known. */
int filesNotRead(const QString &datalist, int *files);
/* the same in words, with their names; empty: all are read */
QString notReadText(const QString &datalist);
/* the installed version reads such files */
bool readsBlanks();

/* the files that a step shows as its results, as they are written in the script; sure: it writes them, else they are only named in it */
QStringList resultNames(const Workflow &workflow, int node, bool *sure);

/* a grid, picture or plot that a run made and that is still there */
struct EarlierResult {
  QString file;    // with its whole path
  QString made;    // the command, or for a difference the two grids
  bool difference; // that was saved from the map
};

/* Remembers each command that ran in a folder, and when. All scripts of a folder share it: a
 * command counts by its text, with the values of the settings. */
class History {
public:
  void open(const QString &folder);
  void close() { *this = History(); }
  bool isOpen() const { return !folder_.isEmpty(); }
  bool isEmpty() const { return runs_.isEmpty(); }
  bool add(const Workflow &workflow, int node, const QDateTime &start, const NodeResult &result, QString *error);

  /* a difference of two grids, saved from the map */
  bool addDifference(const QString &file, const QString &made, QString *error);
  /* of all commands that ran in the folder, also of those that are in no script any more; the newest first */
  QVector<EarlierResult> results() const;

  /* The state of each step: as it ended, None if this command has not run here, Outdated, with the
   * reason, if a file it reads or a step before it is newer. What cannot be judged keeps its state. */
  QVector<NodeResult> judge(const Workflow &workflow, const QStringList &without = {}) const; // without: as if the edits of these swath files were not new
  /* the steps to run so that all results are up to date */
  static QVector<int> toRun(const Workflow &workflow, const QVector<NodeResult> &judged);

private:
  struct Run {
    QVector<QPair<qint64, qint64>> times; // start and end, the last one last
    NodeResult result;
    QString program;
    QStringList writes; // the names of its outputs
    QStringList results; // those to be shown
  };
  bool save(QString *error) const;
  static QStringList keys(const Workflow &workflow);
  QString staleFile(const Workflow &workflow, int node, const QString &key, const QVector<const Run *> &runs, QHash<QString, qint64> *seen) const;

  QString folder_;
  QHash<QString, Run> runs_;
};

/* The text file of one run. It is written while the run goes on. */
class RunRecord {
public:
  /* false, with a message: the folder cannot be written */
  bool begin(const Workflow &workflow, const QVector<int> &steps, const QString &folder, const QString &script, QString *error, const QVector<int> &places = {}); // for each step its number in the script, or -1
  void startStep(const Workflow &workflow, int node);
  void output(const QString &text);
  void note(const QString &text);
  void endStep(const Workflow &workflow, int node, const NodeResult &result);
  void end(const Workflow &workflow, const QString &how);
  QString path() const { return path_; }
  bool isOpen() const { return file_ != nullptr; }

private:
  void write(const QString &text);
  QString number(int node) const;
  QVector<int> places_;
  std::unique_ptr<QFile> file_;
  QString path_, line_;
  QStringList summary_;
  qint64 written_ = 0; // of this step
  bool cut_ = false;
};

/* a file x.lck, with which a program keeps others from changing x */
struct LockFile {
  QString path, program, user, computer, date;
  bool running = false; // a program of this name runs on this computer
};
/* In the folder and the folders in it, where other files that end in .lck are left out, and beside
 * the swath files, wherever they are: for MB-System any file x.lck locks x, also an empty one. */
QVector<LockFile> findLocks(const QString &folder, const QStringList &swath_files = {});
QString describe(const LockFile &lock);

} // namespace hub

#endif
