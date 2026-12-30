/*--------------------------------------------------------------------
 *    The MB-system:  hub_runner.h  26/12/2026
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
/* Runs the nodes of a workflow with bash, in a terminal of its own, one after the other. */
#ifndef HUB_RUNNER_H_
#define HUB_RUNNER_H_

#include <functional>
#include <memory>

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include "hub_workflow.h"

class QSocketNotifier;
class QTimer;

namespace hub {

enum class NodeState { None, Waiting, Running, Done, Warning, Failed, Stopped, Outdated };

struct NodeResult {
  NodeState state = NodeState::None;
  int exit_code = 0;
  qint64 milliseconds = 0;
  QString message; // Warning, Failed
  bool follows = false; // Outdated: only because of a step before it
};

/* The whole run is one bash process, as when the user runs the script: settings, cd and
 * functions work across nodes. Between the nodes the script reports through the terminal
 * which one starts and how it ended, so these reports come in order with the output. */
/* Started by an icon, a program does not have the PATH of the terminal: adds its own folder if
 * MB-System is there, on macOS the usual ones for GMT, and on Windows the programs that come with bash. */
void completePath(const QString &own_folder);

/* the bash that runs the scripts: on Windows the one that was installed with MB-System, or another in the
 * PATH; empty if there is none */
QString findBash(const QString &own_folder);

/* first, first + 1, ..., last */
QVector<int> stepRange(int first, int last);

class Runner : public QObject {
  Q_OBJECT
public:
  explicit Runner(QObject *parent = nullptr);
  ~Runner() override; // stops a run

  bool isRunning() const { return process_ != nullptr; }
  /* Runs these nodes (in the order of the script) in the folder. The settings before them, and shell
   * text that changes the shell (cd, export, functions), run too. */
  bool start(const Workflow &workflow, const QVector<int> &nodes, const QString &folder, bool stop_at_error, QString *error);
  void stop();
  /* for the next run: a stand-in before the viewers in the PATH keeps plots and pictures closed */
  void setHoldsPlots(bool on) { holds_plots_ = on; }
  void sendInput(const QString &text); // to the program that runs, as if typed
  /* For runs without a window: the programs read the standard input of this process, as when bash runs the
   * script. What is typed in a terminal is passed on. */
  void useStandardInput() { standard_input_ = true; }
  bool usesStandardInput() const { return standard_input_; }

  /* For the next run: other texts for some of its steps, by their numbers. Right before such a step
   * the function tells if the other text runs. */
  void setOtherTexts(const QHash<int, QString> &texts, const std::function<bool(int)> &use) { other_texts_ = texts, use_other_ = use; }

  /* the script that start() gives to bash; for tests */
  static QString runScript(const Workflow &workflow, const QVector<int> &nodes, bool stop_at_error, const QString &token, const QHash<int, QString> &other_texts = {});
  /* programs of these nodes that are not found */
  static QStringList missingPrograms(const Workflow &workflow, const QVector<int> &nodes);

signals:
  void output(const QString &text); // may hold \r, no other control characters
  void nodeStarted(int node);
  void nodeFinished(int node, const hub::NodeResult &result);
  void finished(bool success, bool stopped);

private:
  void readTerminal();
  void take(const QString &text);
  QString decode(const char *data, qsizetype size);
  void report(const QStringList &fields);
  void endNode(int code, const QString &folder, bool script_ended = false, int crash_code = 0);
  void processEnded(int code, QProcess::ExitStatus status);
  void closeTerminal();
  void readLines(const QString &text); // looks for messages of failure
  bool launch(const QString &bash, QString *error);
  void answer(const char *word); // to bash, which waits for it
#ifdef Q_OS_WIN
  void endAll();
  void *job_ = nullptr, *answers_ = nullptr;
  QTimer *gather_ = nullptr; // of process_
#else
  void passInput();
  void signalAll(int signal);
  QSocketNotifier *typed_ = nullptr;
  QSocketNotifier *notifier_ = nullptr;
  int terminal_ = -1;
  int go_[2] = {-1, -1}; // a pipe: after each step bash waits for the word to go on
  qint64 pid_ = 0;
#endif

  std::unique_ptr<QTemporaryFile> script_;
  std::unique_ptr<QTemporaryDir> stand_ins_;
  bool holds_plots_ = false;
  QHash<int, QString> other_texts_;
  std::function<bool(int)> use_other_;
  bool standard_input_ = false;
  QProcess *process_ = nullptr;
  bool stop_at_error_ = false;
  QString line_, complaint_; // the last, unfinished line; the first message of failure of the step
  bool crashed_ = false;     // a program inside the step did,
  bool behind_ = false;      // or one that runs in the background
  int locked_ = 0;           // files that mbprocess left out
  bool gave_up_ = false;     // the message says that the program did not do its work
  QByteArray bytes_; // the start of a character whose end has not come yet
  QString pending_, token_;
  QVector<Node> nodes_;
  int last_ = -1; // of the nodes that run
  int current_ = -1;
  bool stopped_ = false, failed_ = false;
  QDateTime node_start_;
  QElapsedTimer clock_, stop_clock_;
};

} // namespace hub

#endif
