/*--------------------------------------------------------------------
 *    The MB-system:  hub_widget.h  26/12/2026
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
/* The Central Hub as a widget that another program can hold: workflow, options, script and output. */
#ifndef HUB_WIDGET_H_
#define HUB_WIDGET_H_

#include <memory>

#include <QElapsedTimer>
#include <QJsonObject>
#include <QPixmap>
#include <QPointF>
#include <QSet>
#include <QThreadPool>
#include <QVector>
#include <QWidget>

#include "hub_history.h"
#include "hub_runner.h"
#include "hub_selection.h"
#include "hub_workflow.h"

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTabWidget;
class QToolButton;
class QUndoStack;

namespace hub {

class Canvas;
class OptionsPanel;
class OutputPanel;
class ResultsPanel;
class SurveyPanel;
class MapPanel;

class HubWidget : public QWidget {
  Q_OBJECT
public:
  explicit HubWidget(QWidget *parent = nullptr);
  ~HubWidget() override; // stops a run

  bool openScript(const QString &path, QString *error);
  /* the script and, beside it, the node positions */
  bool saveScript(const QString &path, QString *error);
  /* without a file; other text counts as not saved. folder: where it runs, else as before */
  void newScript(const QString &text = "#!/bin/bash\n", const QString &folder = QString());
  bool isOpen() const { return open_; }
  const QString &path() const { return path_; } // empty: not saved yet
  bool isModified() const;
  const Workflow &workflow() const { return *workflow_; }

  /* where the script runs: the folder of the script, unless changed */
  const QString &folder() const { return folder_; }
  void setFolder(const QString &folder);
  void editSetting(int setting, const QString &value);
  bool run(int first, int last) { return run(stepRange(first, last)); }
  bool run(const QVector<int> &steps); // in the order of the script; shows a message in the output if it cannot start
  /* Only on the files that are switched on in Survey Files. The results get names of their own. */
  bool runOnSelection(const QVector<int> &steps, bool needed = false); // needed: without swath files and averages that are up to date
  int filesOn(int *files) const; // and how many there are
  /* the switch beside the button Run: all files, or only those that are on */
  void setOnlyOn(bool on);
  bool onlyOn() const { return only_on_; }
  void keepView() const; // the files that are on and the grid, beside a script that was saved
  /* The normal mode hides what a first map does not need; it changes no result. */
  void setSimple(bool on);
  bool isSimple() const { return simple_; }
  bool isRunning() const { return runner_->isRunning(); }
  QString runProgress() const; // how many steps are done, and the time since the start; empty: no run
  /* Opens these swath files in mbeditviz-qt, mbedit-qt, mbnavedit-qt or mbvelocitytool-qt, which takes
   * only the first one. When it is closed, processes what was changed, if wanted. */
  void editFiles(const QStringList &files, const QString &editor = "mbeditviz-qt");
  /* grid: also makes the grid that the map shows again */
  bool processFiles(const QStringList &files, bool grid);
  /* what follows when an editor is closed and files were edited */
  enum class AfterEdit { Ask, ProcessAndGrid, Process };
  void setAfterEdit(AfterEdit what);
  AfterEdit afterEdit() const { return after_edit_; }
  const NodeResult &result(int node) const { return results_[node]; }

  Canvas *canvas() const { return canvas_; }
  OptionsPanel *options() const { return options_; }
  OutputPanel *output() const { return output_; }
  Runner *runner() const { return runner_; }
  const QUndoStack *undoStack() const { return undo_; } // to change it: undo() and redo()

  /* Changes of the steps, each with undo. They return false and show why if not possible. */
  bool addStep(int after, const QString &text, int from = -1, int from_pin = -1, const QPointF *at = nullptr, bool before = false);
  bool addTyped(int after, const QString &text, const QPointF *at = nullptr, bool before = false); // as it is: only the files it names connect it
  bool addCommand(int after, const QString &command, int from = -1, int from_pin = -1, const QPointF *at = nullptr);
  bool addCommandBefore(int node, const QString &command);
  void setWarning(const QString &text); // stays above all else
  QString warning() const;
  bool connectSteps(int from, int from_pin, int to, int to_pin);
  bool disconnectWire(int wire);
  bool moveSelected(int by);
  bool replaceSelected(const QString &text);
  /* Zones: parts of the script that are run as a whole */
  bool startZone(int node, const QString &name);
  bool endZone(int node); // with this step
  bool makeZone(int first, int last, const QString &name);
  bool renameZone(int zone, const QString &name);
  bool removeZone(int zone); // its steps stay
  bool suggestZones();       // for a script without zones
  void askRenameZone(int zone);
  int selectedZone(); // of the selected steps; -1, with a message if there is none
  QString notice() const; // the message shown above the workflow

public slots:
  void chooseStep(); // asks which one, and adds it after the selected step, or after the last one
  void chooseStepBefore(); // before the selected step, or before the first one
  void deleteSelected();
  void switchSelected(); // off, or on again if all are off
  bool selectedAreOff() const;
  void duplicateSelected();
  void editSelected(); // asks for the text of the step
  void undo(); // not during a run: its steps would be others
  void redo();
  void runNow(); // the button Run: what is needed, or all on the files that are on
  void runAll();
  void runFromSelected();
  void runChangedSteps(); // what is out of date, was changed or has not run
  void runSelected(); // one or several
  void runZone(int zone, bool onward); // onward: and all steps after it
  void runSteps(const QVector<int> &steps, bool needed = false); // on the files chosen beside the button Run
  void askStartZone(); // at the first selected step, or of all if several are selected
  void endZoneHere();  // at the last selected step
  void foldZones(bool on); // all
  void stop();
  /* Writes a record of each run into the working folder, and remembers there which steps ran, so
   * that the Hub knows also later what is out of date. Off unless the program asks for it. */
  void setKeepsRecords(bool on);
  /* plots that the scripts would open during a run stay closed; the tab Results shows them */
  void setHoldsPlots(bool on) { holds_plots_ = on; }
  bool keepsRecords() const { return keeps_; }
  QString lastRecord() const; // the newest record of the working folder
  void checkFiles();          // looks again what is out of date, after a change outside of the Hub
  void removeLocks();         // shows the lock files and asks
  ResultsPanel *results() const { return results_panel_; }
  MapPanel *map() const { return map_; }        // as survey()
  SurveyPanel *survey() const { return survey_; } // hidden until a window shows it, for example in a dock
  const Catalog &catalog() const { return catalog_; }

signals:
  void mapWanted(); // to be shown
  void editorClosed(const QStringList &changed); // files with new edits
  void modeChanged();
  void afterEditChanged();
  void opened();  // another script
  void changed(); // another script, saved, edited, or a node moved
  void runChanged();

private:
  friend class EditCommand;
  void showNode(int node);
  bool start(const QVector<int> &steps); // of running()
  const Workflow &running() const { return other_ ? *other_ : *workflow_; }
  int placeOf(int step) const { return places_.isEmpty() ? step : places_.value(step, -1); }
  int gridStep(bool *selection) const; // that makes the grid on the map; -1: none
  QVector<int> plotSteps(int grid) const;
  Edit askNewNames(const Edit &edit, int node); // the edit, or with the later steps
  QJsonObject view() const; // of the survey, as it is kept beside the script
  void askProcess(const QStringList &files);
  void askProfile(const QString &from, const QStringList &files); // the sound speed of one file for all of these
  void showFiles(); // the thumbnails, if they are in view
  void markLines(); // of the selected and the running step in the script
  void setRunningNode(int node); // -1: none
  void editArguments(int node, const QVector<Argument> &arguments);
  /* another text; from: for each new node the old one, or -1 with its place */
  void replaceText(const QString &text, const QVector<int> &from, const QVector<QPointF> &places, const QVector<bool> &placed);
  bool apply(const Edit &edit, const QString &what, int select, const QPointF *at = nullptr);
  void chooseStepAt(const QPointF *at, int from, int from_pin);
  void showMenu(QPoint global, QPointF at, int node, int wire);
  void showZoneMenu(QPoint global, int zone);
  void showNotice(const QString &text, bool bad = true);
  void showWorkflow(std::unique_ptr<Workflow> next, const QString &path, const QString &folder);
  void setResult(int node, const NodeResult &result);
  void updateRunButtons();
  void updateFilesSwitch();
  void showTab(QWidget *tab); // also one behind Details
  void setDetails(bool on);
  void findLocksLater();
  void keepGrids(const QVector<int> &steps); // as they are before the run
  int oneStep(); // the selected one; -1, with a message if there are several

  Catalog catalog_;
  QString catalog_error_;
  std::unique_ptr<Workflow> workflow_;
  QString path_, folder_;
  int running_node_ = -1;
  std::unique_ptr<Workflow> other_; // what runs, if it is not the script itself
  QVector<int> places_;             // for each of its steps the one of the script, or -1; empty: the same
  QString about_;                   // which files it runs on
  QHash<int, ReadableStep> readable_; // of the steps that run, if this version leaves out files
  QSet<int> read_instead_;            // those that ran so
  QProcess *editor_ = nullptr;
  AfterEdit after_edit_ = AfterEdit::Ask;
  QStringList edited_; // during a run: to process when it has ended
  int covered_ = -1; // the step of the script that has nothing left to do when the edited files are processed
  int processing_ = -1; // the step of the run that processes them
  QString edited_in_;  // the working folder then
  History history_;
  RunRecord record_;
  bool keeps_ = false, holds_plots_ = false;
  QDateTime step_start_;
  bool changed_only_ = false; // the last run was runChangedSteps()
  ResultsPanel *results_panel_;
  SurveyPanel *survey_;
  MapPanel *map_;
  QToolButton *run_, *files_use_, *details_, *normal_, *advanced_;
  QAction *use_all_, *use_on_;
  QPixmap clock_; // steps are out of date
  bool simple_ = false, only_on_ = false;
  QSet<QString> off_before_;
  QString view_folder_; // the working folder of the saved script
  QPushButton *locks_;
  QThreadPool lock_pool_;
  QHash<int, QStringList> kept_grids_; // by step of the run
  bool finding_locks_ = false, find_again_ = false;
  bool moved_ = false, open_ = false;
  QVector<NodeResult> results_;
  QVector<int> run_steps_; // of the last run
  int run_total_ = 0, run_done_ = 0, run_failed_ = 0; // with steps that are not in the script
  QElapsedTimer run_clock_;
  Runner *runner_;
  QUndoStack *undo_;
  Canvas *canvas_;
  OptionsPanel *options_;
  OutputPanel *output_;
  QPlainTextEdit *text_;
  QTabWidget *tabs_;
  QAction *run_all_, *run_from_, *run_one_;
  QPushButton *stop_, *change_folder_;
  QCheckBox *stop_at_error_;
  QLabel *folder_label_, *notice_;
  QToolButton *add_step_;
  QLabel *warning_;
};

} // namespace hub

#endif
