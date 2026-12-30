/*--------------------------------------------------------------------
 *    The MB-system:  hub_widget.cc  26/12/2026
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

#include "hub_widget.h"

#include <algorithm>
#include <functional>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>

#include "hub_add.h"
#include "hub_canvas.h"
#include "hub_options.h"
#include "hub_output.h"
#include "hub_map.h"
#include "hub_results.h"
#include "hub_selection.h"
#include "hub_tree.h"

namespace hub {

namespace {

const QColor kGood(27, 115, 40), kBad(198, 40, 40), kCheck(170, 85, 0);

bool writeFile(const QString &path, const QByteArray &data, QString *error) {
  QSaveFile f(path);
  f.setDirectWriteFallback(true);
  if (f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit())
    return true;
  *error = path + ": " + f.errorString();
  return false;
}

} // namespace

/* The whole script before and after: simple, and scripts are small. A node that only one side
 * has keeps its place for when it comes back. */
class EditCommand : public QUndoCommand {
public:
  struct Side {
    QString text;
    QVector<int> from; // for each node of this side the one of the other
    QVector<QPointF> places;
    QVector<bool> placed;
  };
  EditCommand(HubWidget *hub, const Side &before, const Side &after, const QString &what)
      : QUndoCommand(what), hub_(hub), before_(before), after_(after) {}
  void undo() override { change(&after_, before_); }
  void redo() override { change(&before_, after_); }

private:
  void change(Side *now, const Side &next) {
    const QVector<Node> &nodes = hub_->workflow().nodes();
    for (int i = 0; i < nodes.size(); i++) {
      now->places[i] = nodes[i].position;
      now->placed[i] = true;
    }
    hub_->replaceText(next.text, next.from, next.places, next.placed);
  }
  HubWidget *hub_;
  Side before_, after_;
};

/* a datalist of these files, with what the survey says about them */
static QString listOf(const QStringList &files, const SurveyItem &survey, const QString &folder) {
  QSet<QString> others;
  std::function<void(const SurveyItem &)> take = [&](const SurveyItem &i) {
    if (i.kind == SurveyItem::Kind::File && !files.contains(i.path))
      others << i.path;
    for (const SurveyItem &k : i.items)
      take(k);
  };
  take(survey);
  return datalistText(survey, others, folder);
}

HubWidget::HubWidget(QWidget *parent) : QWidget(parent), workflow_(new Workflow) {
  catalog_.load(":/mbhub/catalogue", &catalog_error_);
  *workflow_ = Workflow::fromText(QString(), catalog_);
  runner_ = new Runner(this);
  undo_ = new QUndoStack(this);

  canvas_ = new Canvas;
  options_ = new OptionsPanel;
  output_ = new OutputPanel;
  text_ = new QPlainTextEdit;
  text_->setReadOnly(true);
  text_->setLineWrapMode(QPlainTextEdit::NoWrap);
  text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  text_->setPlaceholderText("Open a script with File > Open Script");
  text_->setAccessibleName("Script");
  tabs_ = new QTabWidget;
  tabs_->addTab(text_, "Script");
  tabs_->addTab(output_, "Output");
  results_panel_ = new ResultsPanel;
  tabs_->addTab(results_panel_, "Results");
  survey_ = new SurveyPanel(this);
  survey_->hide();
  map_ = new MapPanel(this);
  map_->hide();
  survey_->readFor(map_);
  connect(survey_, &SurveyPanel::surveyRead, map_, [this] { map_->setSurvey(survey_->survey(), survey_->off()); });
  connect(survey_, &SurveyPanel::switched, map_, [this] { map_->setSwitchedOff(survey_->off()); });
  connect(survey_, &SurveyPanel::filesSelected, map_->view(), &MapView::setSelected);
  connect(map_->view(), &MapView::selectionChanged, survey_, &SurveyPanel::selectFiles);
  connect(survey_, &SurveyPanel::zoomWanted, map_, [this](const QStringList &files) {
    emit mapWanted();
    map_->zoomTo(files);
  });
  connect(map_, &MapPanel::menuWanted, survey_, &SurveyPanel::showMenuFor);
  connect(survey_, &SurveyPanel::editWanted, this, &HubWidget::editFiles);
  connect(this, &HubWidget::editorClosed, this, &HubWidget::askProcess, Qt::QueuedConnection);
  /* what was edited during a run */
  connect(this, &HubWidget::runChanged, this, [this] {
    if (isRunning() || edited_.isEmpty())
      return;
    const QStringList files = std::exchange(edited_, {});
    if (edited_in_ == folder_)
      askProcess(files);
  }, Qt::QueuedConnection);
  connect(map_, &MapPanel::shown, this, [this] {
    survey_->refresh();
    showFiles();
  });
  connect(survey_, &SurveyPanel::switched, this, [this] {
    if (open_) {
      moved_ = true;
      emit changed();
    }
  });
  auto *corner = new QWidget;
  auto *corner_layout = new QHBoxLayout(corner);
  corner_layout->setContentsMargins(0, 0, 12, 0);
  corner_layout->addWidget(results_panel_->sizeSlider());
  tabs_->setCornerWidget(corner);
  results_panel_->sizeSlider()->hide();
  connect(tabs_, &QTabWidget::currentChanged, this, [this] { results_panel_->sizeSlider()->setVisible(tabs_->currentWidget() == results_panel_); });
  connect(tabs_, &QTabWidget::currentChanged, this, &HubWidget::showFiles);

  add_step_ = new QToolButton;
  add_step_->setText("Add Step...");
  add_step_->setPopupMode(QToolButton::MenuButtonPopup);
  add_step_->setToolTip("Adds a step after the selected one, or after the last. The arrow also adds it before the selected one, or before the first.\nAlso: double-click the empty canvas, or pull a wire from a file to it.");
  auto *where = new QMenu(add_step_);
  where->addAction("Add Step Before...", this, &HubWidget::chooseStepBefore);
  where->addAction("Add Step After...", this, &HubWidget::chooseStep);
  add_step_->setMenu(where);
  warning_ = new QLabel;
  warning_->setWordWrap(true);
  warning_->setTextFormat(Qt::PlainText);
  warning_->setContentsMargins(10, 6, 10, 6);
  warning_->setStyleSheet("background: #ffc107; color: #202020; font-weight: bold");
  warning_->hide();
  notice_ = new QLabel;
  notice_->setWordWrap(true);
  notice_->setTextFormat(Qt::PlainText);
  notice_->setContentsMargins(10, 4, 10, 6);
  notice_->hide();
  run_ = new QToolButton;
  run_->setText("Run");
  run_->setAccessibleName("Run");
  run_->setPopupMode(QToolButton::MenuButtonPopup);
  run_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  QFont bold = run_->font();
  bold.setBold(true);
  run_->setFont(bold);
  QPixmap clock(64, 64);
  clock.fill(Qt::transparent);
  {
    QPainter painter(&clock);
    drawClock(&painter, QPointF(32, 32), 28, true);
  }
  clock_ = clock;
  auto *more = new QMenu(run_);
  more->setToolTipsVisible(true);
  run_all_ = more->addAction("Run All Steps", this, &HubWidget::runAll);
  run_from_ = more->addAction("Run From Here", this, &HubWidget::runFromSelected);
  run_from_->setToolTip("Runs the selected step and all steps after it");
  run_one_ = more->addAction("Run This Step", this, &HubWidget::runSelected);
  run_one_->setToolTip("Runs the selected steps, in the order of the script.\nSeveral: hold Shift and click them, or hold Shift and draw a frame around them.");
  run_->setMenu(more);
  files_use_ = new QToolButton;
  files_use_->setAccessibleName("Files to use");
  files_use_->setPopupMode(QToolButton::InstantPopup);
  files_use_->setToolTip("The files that a run uses. Files are switched off in the panel Survey Files.\nOnly those that are on: the results get names of their own, map_selection.grd for map.grd.");
  auto *which = new QMenu(files_use_);
  use_all_ = which->addAction("All Files", this, [this] { setOnlyOn(false); });
  use_on_ = which->addAction("Only Those That Are On", this, [this] { setOnlyOn(true); });
  for (QAction *a : {use_all_, use_on_})
    a->setCheckable(true);
  files_use_->setMenu(which);
  files_use_->hide();
  auto *modes = new QWidget;
  auto *modes_layout = new QHBoxLayout(modes);
  modes_layout->setContentsMargins(0, 0, 0, 0);
  modes_layout->setSpacing(0);
  normal_ = new QToolButton;
  normal_->setText("Normal");
  normal_->setToolTip("Shows what a first map needs");
  advanced_ = new QToolButton;
  advanced_->setText("Advanced");
  advanced_->setToolTip("Shows everything. Scripts and results are the same in both.");
  for (QToolButton *b : {normal_, advanced_}) {
    b->setCheckable(true);
    b->setAutoExclusive(true);
    modes_layout->addWidget(b);
  }
  advanced_->setChecked(true);
  details_ = new QToolButton;
  details_->setText("Details");
  details_->setCheckable(true);
  details_->setToolTip("Shows the script and what the programs print");
  details_->hide();
  corner_layout->addWidget(details_);
  locks_ = new QPushButton;
  locks_->setToolTip("A program that crashed or was stopped has left lock files (*.lck).\nmbprocess leaves out the swath files that are locked.");
  locks_->hide();
  stop_ = new QPushButton("Stop");
  stop_at_error_ = new QCheckBox("Stop at the first error");
  stop_at_error_->setChecked(true);
  stop_at_error_->setToolTip("Off: goes on after an error, as bash does with the script");
  folder_label_ = new QLabel;
  folder_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  folder_label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  change_folder_ = new QPushButton("Change...");
  change_folder_->setToolTip("The folder with the data, where the script runs");
  auto *bar = new QHBoxLayout;
  bar->setContentsMargins(8, 6, 8, 2);
  for (QWidget *w : std::initializer_list<QWidget *>{run_, files_use_, stop_, add_step_, stop_at_error_, locks_})
    bar->addWidget(w);
  bar->addSpacing(16);
  bar->addWidget(new QLabel("Working folder:"));
  bar->addWidget(folder_label_, 1);
  bar->addWidget(change_folder_);
  bar->addSpacing(12);
  bar->addWidget(modes);

  auto *left = new QSplitter(Qt::Vertical);
  left->addWidget(canvas_);
  left->addWidget(tabs_);
  left->setStretchFactor(0, 1);
  left->setSizes({560, 260});
  auto *both = new QSplitter(Qt::Horizontal);
  both->addWidget(left);
  both->addWidget(options_);
  both->setStretchFactor(0, 1);
  both->setSizes({980, 420});
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(warning_);
  layout->addLayout(bar);
  layout->addWidget(notice_);
  layout->addWidget(both, 1);

  connect(add_step_, &QToolButton::clicked, this, &HubWidget::chooseStep);
  /* these replace the workflow: not inside the mouse event of the canvas */
  connect(canvas_, &Canvas::connectRequested, this, &HubWidget::connectSteps, Qt::QueuedConnection);
  connect(canvas_, &Canvas::deleteRequested, this, &HubWidget::deleteSelected, Qt::QueuedConnection);
  connect(canvas_, &Canvas::menuRequested, this, &HubWidget::showMenu, Qt::QueuedConnection);
  connect(canvas_, &Canvas::zoneMenuRequested, this, &HubWidget::showZoneMenu, Qt::QueuedConnection);
  connect(canvas_, &Canvas::runZoneRequested, this, &HubWidget::runZone, Qt::QueuedConnection);
  connect(canvas_, &Canvas::addRequested, this, [this](QPointF at, int from, int pin) { chooseStepAt(&at, from, pin); },
          Qt::QueuedConnection);
  connect(run_, &QToolButton::clicked, this, &HubWidget::runNow);
  connect(normal_, &QToolButton::clicked, this, [this] { setSimple(true); });
  connect(advanced_, &QToolButton::clicked, this, [this] { setSimple(false); });
  connect(details_, &QToolButton::toggled, this, &HubWidget::setDetails);
  connect(survey_, &SurveyPanel::switched, this, [this] { // who switches a file off wants a run without it
    int files = 0;
    const bool less = !off_before_.contains(survey_->off()) && filesOn(&files) < files;
    setOnlyOn(only_on_ || less);
  });
  connect(survey_, &SurveyPanel::surveyRead, this, &HubWidget::updateFilesSwitch);
  connect(survey_, &SurveyPanel::surveyRead, this, &HubWidget::findLocksLater); // the survey knows of more
  connect(locks_, &QPushButton::clicked, this, &HubWidget::removeLocks);
  connect(stop_, &QPushButton::clicked, this, &HubWidget::stop);
  connect(change_folder_, &QPushButton::clicked, this, [this] {
    const QString f = QFileDialog::getExistingDirectory(this, "Working Folder", folder_);
    if (!f.isEmpty() && f != folder_) {
      setAfterEdit(AfterEdit::Ask);
      setFolder(f);
      moved_ = true;
      emit changed();
    }
  });
  connect(canvas_, &Canvas::nodeSelected, this, &HubWidget::showNode);
  connect(results_panel_, &ResultsPanel::nodeWanted, canvas_, &Canvas::pointAt);
  connect(map_, &MapPanel::equalizedChanged, results_panel_, &ResultsPanel::setEqualized);
  connect(results_panel_, &ResultsPanel::mapWanted, this, [this](const QString &grid) {
    emit mapWanted();
    showFiles();
    map_->showGrid(grid);
  });
  connect(map_, &MapPanel::differenceSaved, this, [this](const QString &file, const QString &made) {
    QString error;
    if (history_.isOpen() && !history_.addDifference(file, made, &error))
      output_->appendNote("Not remembered in the results. " + error, kCheck);
    showFiles();
  });
  connect(results_panel_, &ResultsPanel::filesChanged, this, &HubWidget::showFiles);
  connect(canvas_, &Canvas::pulsed, this, [this](qreal strength) {
    pulseLines(text_, strength);
    output_->pulse(strength);
  });
  connect(canvas_, &Canvas::nodeMoved, this, [this] {
    moved_ = true;
    emit changed();
  });
  connect(undo_, &QUndoStack::cleanChanged, this, &HubWidget::changed);
  connect(options_, &OptionsPanel::settingEdited, this, &HubWidget::editSetting);
  connect(options_, &OptionsPanel::argumentsEdited, this, &HubWidget::editArguments);
  connect(text_, &QPlainTextEdit::cursorPositionChanged, this, [this] {
    if (!text_->hasFocus())
      return;
    const QTextCursor c = text_->textCursor();
    const int top = text_->document()->findBlock(c.selectionStart()).blockNumber() + 1;
    const int bottom = text_->document()->findBlock(c.selectionEnd()).blockNumber() + 1;
    QVector<int> steps;
    for (int i = 0; i < workflow_->nodes().size(); i++) {
      const Statement &s = workflow_->script().statements[workflow_->nodes()[i].statement];
      if (bottom >= s.first_line && top <= s.last_line)
        steps << i;
    }
    if (steps.size() == 1)
      canvas_->selectNode(steps.first());
    else if (!steps.isEmpty())
      canvas_->selectNodes(steps);
  });

  connect(output_, &OutputPanel::inputEntered, runner_, &Runner::sendInput);
  connect(runner_, &Runner::output, output_, &OutputPanel::append);
  connect(runner_, &Runner::output, this, [this](const QString &text) { record_.output(text); });
  connect(runner_, &Runner::nodeStarted, this, [this](int i) {
    const Workflow &w = running();
    const Node &n = w.nodes()[i];
    NodeResult r;
    r.state = NodeState::Running;
    setResult(placeOf(i), r);
    step_start_ = QDateTime::currentDateTime();
    if (record_.isOpen())
      record_.startStep(w, i);
    QString program = QStandardPaths::findExecutable(n.command);
    output_->appendNote((placeOf(i) >= 0 ? QString("%1. ").arg(placeOf(i) + 1) : QString()) + QString("%1%2").arg(n.title, program.isEmpty() ? "" : "   [" + program + "]"));
    output_->appendCommand(w.script().statements[n.statement].text);
    setRunningNode(placeOf(i));
    if (n.description && n.description->window)
      output_->appendNote("This step opens a window. The run goes on when you close it.", kCheck);
    static const QRegularExpression question("(^|[;\\n]\\s*)read\\s");
    if (question.match(w.script().statements[n.statement].text).hasMatch()) {
      output_->appendNote(runner_->usesStandardInput() ? "This step reads an answer from the standard input."
                                                       : "This step asks a question. Type the answer in the line below and press Return.", kCheck);
      showTab(output_);
      output_->focusInput();
    }
  });
  connect(runner_, &Runner::nodeFinished, this, [this](int i, const NodeResult &ended) {
    NodeResult r = ended;
    if (r.state == NodeState::Done || r.state == NodeState::Warning)
      run_done_++;
    else if (r.state == NodeState::Failed)
      run_failed_++;
    const Workflow &w = running();
    const int place = placeOf(i);
    if (r.state == NodeState::Done)
      for (const Pin &p : w.nodes()[i].inputs)
        if (p.type == "datalist" && p.file.endsWith(".mb-1") && r.state == NodeState::Done) {
          QString list = p.file;
          if (read_instead_.contains(i))
            for (const QPair<QString, QString> &d : readable_[i].datalists)
              if (d.first == p.file)
                list = d.second;
          if (const QString text = notReadText(QDir(folder_).filePath(list)); !text.isEmpty()) {
            r.state = NodeState::Warning;
            r.message = text;
          }
        }
    output_->clearMark();
    setRunningNode(-1);
    if (r.state == NodeState::Failed)
      showTab(output_);
    setResult(place, r);
    if (record_.isOpen())
      record_.endStep(w, i, r);
    /* the grid of before takes its place now: a step that failed made no new one */
    for (const QString &grid : kept_grids_.take(i)) {
      const QString kept = earlierGrid(grid, folder_);
      if (r.state == NodeState::Done || r.state == NodeState::Warning) {
        QFile::remove(kept);
        QFile::rename(kept + ".new", kept);
      }
      else
        QFile::remove(kept + ".new");
    }
    if (history_.isOpen()) {
      QString error;
      if (!history_.add(w, i, step_start_, r, &error) && record_.isOpen()) // else it was said before
        output_->appendNote("Not remembered that this step ran. " + error, kCheck);
      /* only the edits had made it out of date */
      if (other_ && i == processing_ && covered_ >= 0 && r.state == NodeState::Done)
        history_.add(*workflow_, covered_, step_start_, r, &error);
    }
    showFiles();
    survey_->refresh();
    for (int d : place >= 0 ? workflow_->dependents(place) : QVector<int>()) // they used the files of before
      if (r.state != NodeState::Stopped && (results_[d].state == NodeState::Done || results_[d].state == NodeState::Warning)) {
        NodeResult old = results_[d];
        old.state = NodeState::Outdated;
        old.follows = false; // it starts there, step i is up to date
        setResult(d, old);
      }
    if (!r.message.isEmpty())
      output_->appendNote((place >= 0 ? QString("Step %1").arg(place + 1) : w.nodes()[i].command) + ' ' + r.message + '.', r.state == NodeState::Failed ? kBad : kCheck);
    const Node &n = w.nodes()[i];
    static const QStringList lock = {"mbprocess", "mbclean", "mbvoxelclean", "mbedit", "mbedit-qt", "mbeditviz", "mbeditviz-qt", "mbnavedit", "mbnavedit-qt"};
    if (lock.contains(n.command) && (r.state == NodeState::Stopped || r.exit_code > 128))
      output_->appendNote(n.command + " did not end by itself and may leave lock files (*.lck). \"mbdatalist --unlock\" removes them.", kCheck);
  });
  connect(runner_, &Runner::finished, this, [this](bool success, bool stopped) {
    for (const QStringList &grids : std::as_const(kept_grids_)) // of steps that did not run
      for (const QString &grid : grids)
        QFile::remove(earlierGrid(grid, folder_) + ".new");
    kept_grids_.clear();
    int warnings = 0;
    for (int i : run_steps_) {
      warnings += results_[i].state == NodeState::Warning;
      if (results_[i].state == NodeState::Waiting)
        setResult(i, {});
    }
    if (stopped)
      output_->appendNote("Stopped.", kCheck);
    else if (!success) {
      QStringList failed;
      int first = -1, not_run = 0;
      for (int i : run_steps_)
        if (results_[i].state == NodeState::Failed) {
          failed << QString::number(i + 1);
          first = first < 0 ? i : first;
        }
        else
          not_run += first >= 0 && results_[i].state == NodeState::None;
      QString text = "Ended with an error.";
      if (failed.size() == 1)
        text = QString("Error in step %1, %2: it %3.").arg(first + 1).arg(workflow_->nodes()[first].command, results_[first].message);
      else if (!failed.isEmpty())
        text = "Errors in the steps " + failed.join(", ") + ".";
      if (not_run > 0)
        text += not_run == 1 ? QString(" The step after it did not run.") : QString(" The %1 steps after it did not run.").arg(not_run);
      output_->appendNote(text, kBad);
      showNotice(text);
    }
    else if (warnings)
      output_->appendNote(QString("Finished; %1 to check.").arg(warnings == 1 ? "one step" : QString("%1 steps").arg(warnings)), kCheck);
    else
      output_->appendNote("Finished.", kGood);
    if (record_.isOpen()) {
      record_.end(running(), stopped ? "Stopped." : !success ? "Ended with an error." : warnings ? "Finished; see the steps to check." : "Finished.");
      output_->appendNote("Record of this run: " + record_.path());
    }
    if (other_ && success && !stopped) { // the steps keep the state that they have for the whole survey
      if (places_.isEmpty()) {
        for (int i : run_steps_)
          setResult(i, {});
        showNotice("Finished for " + about_ + ". The results have \"_selection\" in their names; the state of the steps is that for all files.", false);
      }
      else
        showNotice("Finished for " + about_ + ".", false);
    }
    QStringList left_out;
    for (int i : run_steps_)
      if (success && !stopped && results_[i].state == NodeState::Warning && results_[i].message.startsWith("left out") && results_[i].message.contains("blank"))
        left_out << QString("step %1 ").arg(i + 1) + results_[i].message;
    checkFiles();
    if (!left_out.isEmpty())
      showNotice("Finished, but " + left_out.first() + '.' + (left_out.size() == 1 ? QString() : left_out.size() == 2 ? QString(" So did another step.") : QString(" So did %1 other steps.").arg(left_out.size() - 1)));
    if (other_ && places_.isEmpty()) // the last grid of the selection
      for (int i : run_steps_)
        for (const Pin &p : other_->nodes()[i].outputs)
          if (p.type == "grid" && p.main)
            map_->showGrid(QDir::cleanPath(QDir(folder_).absoluteFilePath(p.file)));
    if (success && !stopped && !other_ && changed_only_ && !History::toRun(*workflow_, results_).isEmpty())
      showNotice("The files that this run wrote are used by more steps. Press Run again.", false);
    updateRunButtons();
    emit runChanged();
  });
  setFolder(QDir::homePath());
  showNode(-1);
}

HubWidget::~HubWidget() {
  lock_pool_.waitForDone();
  undo_->blockSignals(true); // it reports its end, also to the window
  runner_->disconnect(this);
  survey_->disconnect(this);
  survey_->disconnect(map_);
  map_->disconnect(this);
  if (editor_)
    editor_->disconnect(this); // it stays open
  if (record_.isOpen())
    record_.end(running(), "The Hub was closed during the run.");
  delete runner_; // stops a run while the rest still exists
  canvas_->disconnect(this);
}

bool HubWidget::isModified() const { return moved_ || !undo_->isClean(); }

void HubWidget::setFolder(const QString &folder) {
  folder_ = QDir::cleanPath(folder);
  folder_label_->setText(QDir::toNativeSeparators(folder_));
  folder_label_->setToolTip(folder_);
  survey_->setFolder(folder_);
  if (keeps_ && folder_ != QDir::homePath())
    history_.open(folder_);
  else
    history_.close();
  checkFiles();
  updateRunButtons();
}

static QString shellProblem(const QString &text) {
  return "This script is written for " + otherShell(text) + ", but the Hub runs scripts with bash.";
}

bool HubWidget::openScript(const QString &path, QString *error) {
  if (isRunning()) {
    *error = "A run is in progress. Stop it first.";
    return false;
  }
  if (!catalog_error_.isEmpty()) {
    *error = catalog_error_;
    return false;
  }
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    *error = path + ": " + f.errorString();
    return false;
  }
  keepView(); // of the script before, which may be the same
  const QByteArray data = f.readAll();
  QString text = QString::fromUtf8(data);
  if (text.toUtf8() != data) { // saving would change it
    *error = path + ": not a UTF-8 text file";
    return false;
  }
  const bool windows_lines = text.contains("\r\n"); // bash takes the \r as a part of the last word
  text.replace("\r\n", "\n");
  auto next = std::make_unique<Workflow>(Workflow::fromText(text, catalog_));
  QString folder = QFileInfo(path).absolutePath();
  QJsonObject survey;
  QFile layout(layoutPath(path));
  if (layout.open(QIODevice::ReadOnly)) {
    const QByteArray json = layout.readAll();
    next->applyLayout(json);
    survey = QJsonDocument::fromJson(json).object()["survey"].toObject();
    const QString saved = QJsonDocument::fromJson(json).object()["folder"].toString();
    if (!saved.isEmpty() && QFileInfo(saved).isDir())
      folder = saved;
  }
  showWorkflow(std::move(next), path, folder);
  survey_->restore(survey);
  setOnlyOn(survey["only_on"].toBool());
  if (const QString grid = survey["grid"].toString(); !grid.isEmpty()) {
    map_->wantGrid(QDir::cleanPath(QDir(folder_).absoluteFilePath(grid)));
    showFiles();
  }
  view_folder_ = folder_;
  if (simple_ && !layout.isOpen()) { // drawn for the first time
    foldZones(true);
    canvas_->fitAll();
    moved_ = false;
    emit changed();
  }
  if (!otherShell(text).isEmpty())
    showNotice(shellProblem(text));
  else if (windows_lines)
    showNotice("This script has the line ends of Windows, which bash cannot read. The Hub uses it, and saves it, with those that bash needs.");
  return true;
}

void HubWidget::newScript(const QString &text, const QString &folder) {
  if (isRunning())
    return;
  keepView(); // of the script before
  showWorkflow(std::make_unique<Workflow>(Workflow::fromText(text, catalog_)), QString(), folder.isEmpty() ? folder_ : folder);
  survey_->restore({}); // all files on
  moved_ = !workflow_->nodes().isEmpty();
  if (moved_)
    emit changed();
}

void HubWidget::showWorkflow(std::unique_ptr<Workflow> next, const QString &path, const QString &folder) {
  map_->wantGrid({});
  canvas_->setWorkflow(nullptr);
  options_->showNode(nullptr, -1);
  workflow_ = std::move(next);
  path_ = path;
  open_ = true;
  results_ = QVector<NodeResult>(workflow_->nodes().size());
  moved_ = false;
  undo_->clear();
  output_->clear();
  text_->setPlainText(workflow_->text());
  canvas_->setWorkflow(workflow_.get());
  canvas_->showStart();
  tabs_->setCurrentWidget(simple_ && !details_->isChecked() ? static_cast<QWidget *>(results_panel_) : text_);
  only_on_ = false;
  setAfterEdit(AfterEdit::Ask); // what was allowed for one survey is not for the next
  setFolder(folder);
  showNode(-1);
  showNotice({});
  emit opened();
  emit changed();
}

QJsonObject HubWidget::view() const {
  QJsonObject o = survey_->state();
  if (only_on_)
    o["only_on"] = true;
  if (!map_->showsFirst() && !map_->gridShown().isEmpty())
    o["grid"] = QDir(folder_).relativeFilePath(map_->gridShown());
  return o;
}

/* no change of the script: not asked for, and written only where the Hub has saved before */
void HubWidget::keepView() const {
  QFile f(layoutPath(path_));
  if (path_.isEmpty() || folder_ != view_folder_ || !f.open(QIODevice::ReadOnly))
    return;
  QJsonObject layout = QJsonDocument::fromJson(f.readAll()).object();
  f.close();
  const QJsonObject now = view();
  if (layout.isEmpty() || layout["survey"].toObject() == now)
    return;
  if (now.isEmpty())
    layout.remove("survey");
  else
    layout["survey"] = now;
  QString error; // nothing is lost without it
  writeFile(f.fileName(), QJsonDocument(layout).toJson(), &error);
}

bool HubWidget::saveScript(const QString &path, QString *error) {
  QJsonObject layout = QJsonDocument::fromJson(workflow_->layoutJson()).object();
  if (folder_ != QFileInfo(path).absolutePath() && !(path_.isEmpty() && folder_ == QDir::homePath()))
    layout["folder"] = folder_;
  if (const QJsonObject survey = view(); !survey.isEmpty())
    layout["survey"] = survey;
  const QFileInfo before(path_);
  const bool executable = !QFileInfo::exists(path) &&
                          (path_.isEmpty() ? workflow_->text().startsWith("#!") : before.exists() && before.isExecutable());
  if (!writeFile(path, workflow_->text().toUtf8(), error) ||
      !writeFile(layoutPath(path), QJsonDocument(layout).toJson(), error))
    return false;
  if (executable) // a copy of a script that can be started can be started too
    QFile::setPermissions(path, QFile::permissions(path) | QFile::ExeOwner | QFile::ExeUser);
  if (path_.isEmpty() && folder_ == QDir::homePath()) // a new script runs where it is saved
    setFolder(QFileInfo(path).absolutePath());
  path_ = path;
  view_folder_ = folder_;
  moved_ = false;
  undo_->setClean();
  emit changed();
  return true;
}

void HubWidget::editSetting(int setting, const QString &value) {
  if (setting >= workflow_->settings().size())
    return;
  const Edit e = workflow_->withSetting(setting, value);
  if (!apply(e, "Change of " + workflow_->settings()[setting].name, -1))
    options_->showNode(workflow_.get(), -1);
}

/* a result with another name: later steps would go on with the file of before, without an error */
Edit HubWidget::askNewNames(const Edit &edit, int node) {
  if (!edit.ok() || isRunning() || !open_ || edit.text == workflow_->text() || edit.from.size() != workflow_->nodes().size())
    return edit;
  for (int i = 0; i < edit.from.size(); i++)
    if (edit.from[i] != i)
      return edit;
  QStringList changes;
  const Edit more = Workflow::fromText(edit.text, catalog_).withNewNames(*workflow_, node, &changes);
  if (changes.isEmpty() || !more.ok())
    return edit;
  QMessageBox box(QMessageBox::Question, "New Name", changes.size() == 1 ? "A later step still uses the old name. Change it there too?" : "Later steps still use the old name. Change it there too?",
                  QMessageBox::NoButton, this);
  box.setInformativeText(changes.mid(0, 12).join('\n') + (changes.size() > 12 ? QString("\nand %1 more").arg(changes.size() - 12) : QString()) +
                         (changes.size() == 1 ? "\n\nElse it goes" : "\n\nElse they go") + " on with the file of the old name, if there is one.");
  QPushButton *too = box.addButton("Change There Too", QMessageBox::AcceptRole);
  box.addButton("Only Here", QMessageBox::RejectRole);
  box.setDefaultButton(too);
  box.exec();
  return box.clickedButton() == too ? joinEdits(edit, more) : edit;
}

void HubWidget::editArguments(int node, const QVector<Argument> &arguments) {
  const Edit e = askNewNames(workflow_->withArguments(node, arguments), node);
  if (!apply(e, "Change of " + workflow_->nodes()[node].command, node)) {
    options_->showNode(workflow_.get(), node);
    options_->showError(e.error);
  }
}

QString HubWidget::notice() const { return notice_->text(); }

void HubWidget::showNotice(const QString &text, bool bad) {
  notice_->setText(text);
  notice_->setStyleSheet(bad ? "color: #c62828; font-weight: bold" : "font-weight: bold");
  notice_->setVisible(!text.isEmpty());
}

bool HubWidget::apply(const Edit &edit, const QString &what, int select, const QPointF *at) {
  if (isRunning() || !open_) {
    showNotice(open_ ? "The steps cannot be changed during a run." : "Open a script or start a new one first.");
    return false;
  }
  if (!edit.ok()) {
    showNotice(edit.error);
    return false;
  }
  showNotice({});
  if (edit.text != workflow_->text()) {
    const int before = workflow_->nodes().size(), after = edit.from.size();
    EditCommand::Side old_side{workflow_->text(), QVector<int>(before, -1), QVector<QPointF>(before), QVector<bool>(before, true)};
    EditCommand::Side new_side{edit.text, edit.from, QVector<QPointF>(after), QVector<bool>(after, false)};
    for (int i = 0; i < after; i++)
      if (edit.from[i] >= 0)
        old_side.from[edit.from[i]] = i;
      else if (at) {
        new_side.places[i] = *at;
        new_side.placed[i] = true;
        at = nullptr; // only one node there
      }
    undo_->push(new EditCommand(this, old_side, new_side, what));
  }
  canvas_->selectNode(select);
  return true;
}

void HubWidget::replaceText(const QString &text, const QVector<int> &from, const QVector<QPointF> &places,
                            const QVector<bool> &placed) {
  const int selected = canvas_->selectedNode();
  auto next = std::make_unique<Workflow>(Workflow::fromText(text, catalog_));
  const Workflow &old = *workflow_;
  const int size = next->nodes().size();
  auto step = [](const Workflow &w, int node) { return w.script().statements[w.nodes()[node].statement].text; };
  auto reads = [](const Workflow &w, int node, const QVector<int> &names) { // from which steps
    QStringList l;
    for (const Wire &x : w.wires())
      if (!x.isOrder() && x.to == node)
        l << QString("%1 %2").arg(names.isEmpty() ? x.from : names[x.from]).arg(w.nodes()[x.from].outputs[x.from_pin].file);
    return l;
  };
  QVector<NodeResult> results(size);
  QVector<bool> outdated(size, false), starts(size, false); // starts: not only because of a step before
  QVector<int> now(old.nodes().size(), -1);
  int show = -1;
  for (int i = 0; i < size; i++) {
    const int o = from[i];
    if (o >= 0) {
      now[o] = i;
      results[i] = results_[o];
      next->setPosition(i, old.nodes()[o].position);
    }
    else if (placed[i])
      next->setPosition(i, places[i]);
    if (o >= 0 && next->nodes()[i].off == old.nodes()[o].off && step(*next, i) == step(old, o) && reads(*next, i, from) == reads(old, o, {}))
      continue;
    if (show < 0 || o < 0) // after undo: where it changed
      show = i;
    outdated[i] = starts[i] = true;
    for (int d : next->dependents(i))
      outdated[d] = true;
  }
  for (int i = 0; i < next->settings().size(); i++) {
    const Setting &s = next->settings()[i];
    if (old.settings().size() == next->settings().size() && old.settings()[i].name == s.name && old.settings()[i].value != s.value)
      for (int u : next->usersOf(i)) {
        outdated[u] = starts[u] = true;
        for (int d : next->dependents(u))
          outdated[d] = true;
      }
  }
  for (int o = 0; o < now.size(); o++)
    if (now[o] < 0)
      for (int d : old.dependents(o))
        if (now[d] >= 0)
          outdated[now[d]] = starts[now[d]] = true;
  if (show < 0 && selected >= 0)
    show = now[selected];
  for (int i = 0; i < size; i++)
    if (next->nodes()[i].off)
      results[i] = {};
    else if (outdated[i] && results[i].state != NodeState::None) {
      results[i].state = NodeState::Outdated;
      results[i].follows = !starts[i];
    }
  /* What is folded stays so, also under a new name. A zone that goes is unfolded first, so that
   * its steps have their room. */
  const bool overlapped = canvas_->zonesOverlap();
  const QVector<Zone> before = old.zones();
  for (int i = 0; i < before.size(); i++) {
    if (!before[i].folded)
      continue;
    int there = before.size() == next->zones().size() ? i : -1;
    for (int k = 0; k < next->zones().size() && there < 0; k++)
      if (next->zones()[k].name == before[i].name)
        there = k;
    if (there >= 0 && !next->zones()[there].isEmpty())
      next->setFolded(there, true);
    else {
      canvas_->setFolded(i, false);
      for (int k = 0; k < size; k++)
        if (from[k] >= 0)
          next->setPosition(k, old.nodes()[from[k]].position);
    }
  }
  canvas_->setWorkflow(nullptr);
  options_->showNode(nullptr, -1);
  workflow_ = std::move(next);
  results_ = results;
  text_->setPlainText(text);
  canvas_->setWorkflow(workflow_.get());
  for (int i = 0; i < size; i++)
    canvas_->setResult(i, results_[i]);
  if (!overlapped && canvas_->zonesOverlap())
    canvas_->arrange();
  canvas_->selectNode(show);
  checkFiles();
  showNode(show);
  emit changed();
}

bool HubWidget::addStep(int after, const QString &text, int from, int from_pin, const QPointF *at, bool before) {
  Edit e = before ? workflow_->insertBefore(after + 1, text) : workflow_->insertStep(after, text);
  const int added = after + 1;
  /* the file of the wire, or of the selected step if it fits; a failure of the latter does not matter */
  QString problem;
  if (e.ok() && added < e.from.size()) {
    const Workflow w = Workflow::fromText(e.text, catalog_);
    const int source = from >= 0 ? from : after;
    if (source >= 0) {
      const Edit c = w.connect(source, from >= 0 ? from_pin : -1, added, -1, options_->style());
      if (c.ok())
        e = joinEdits(e, c);
      else if (from >= 0)
        problem = c.error;
    }
    /* what is still not set: from the nearest step before that has it */
    const int pins = Workflow::fromText(e.text, catalog_).nodes()[added].inputs.size();
    for (int pin = 0; pin < pins; pin++)
      for (int k = after; k >= 0; k--) {
        const Workflow now = Workflow::fromText(e.text, catalog_);
        const QVector<Pin> &inputs = now.nodes()[added].inputs;
        if (pin >= inputs.size() || !inputs[pin].file.isEmpty())
          break;
        const Edit c = now.connect(k, -1, added, pin, options_->style());
        if (c.ok())
          e = joinEdits(e, c);
      }
  }
  if (!apply(e, "Adding a Step", added, at))
    return false;
  if (!problem.isEmpty())
    showNotice("Added, but not connected. " + problem);
  return true;
}

bool HubWidget::addTyped(int after, const QString &text, const QPointF *at, bool before) {
  return apply(before ? workflow_->insertBefore(after + 1, text) : workflow_->insertStep(after, text), "Adding a Step", after + 1, at);
}

bool HubWidget::addCommand(int after, const QString &command, int from, int from_pin, const QPointF *at) {
  return addStep(after, workflow_->newStep(command, options_->style()), from, from_pin, at);
}

bool HubWidget::addCommandBefore(int node, const QString &command) {
  return addStep(node - 1, workflow_->newStep(command, options_->style()), -1, -1, nullptr, true);
}

void HubWidget::chooseStepBefore() {
  if (isRunning() || !open_ || workflow_->nodes().isEmpty()) {
    chooseStep(); // says why not, or adds the first one
    return;
  }
  const QVector<int> selected = canvas_->selectedNodes();
  const int node = selected.isEmpty() ? 0 : *std::min_element(selected.begin(), selected.end());
  AddDialog dialog(catalog_, QString(), this);
  if (dialog.exec() != QDialog::Accepted)
    return;
  if (!dialog.command().isEmpty())
    addCommandBefore(node, dialog.command());
  else
    addTyped(node - 1, dialog.text(), nullptr, true);
}

void HubWidget::setWarning(const QString &text) {
  warning_->setText(text);
  warning_->setVisible(!text.isEmpty());
}

QString HubWidget::warning() const { return warning_->text(); }

void HubWidget::chooseStep() { chooseStepAt(nullptr, -1, -1); }

void HubWidget::chooseStepAt(const QPointF *at, int from, int from_pin) {
  if (isRunning() || !open_) {
    apply({}, {}, -1); // says why
    return;
  }
  const int selected = canvas_->selectedNode(), last = int(workflow_->nodes().size()) - 1;
  AddDialog dialog(catalog_, from >= 0 ? workflow_->nodes()[from].outputs[from_pin].type : QString(), this);
  if (dialog.exec() != QDialog::Accepted)
    return;
  /* files of several steps, e.g. what mbprocess writes, need the datalist too: after both */
  int after = from >= 0 ? from : selected >= 0 ? selected : last;
  if (!dialog.command().isEmpty())
    addCommand(after, dialog.command(), from, from_pin, at);
  else if (from >= 0)
    addStep(after, dialog.text(), from, from_pin, at);
  else
    addTyped(after, dialog.text(), at);
}

bool HubWidget::connectSteps(int from, int from_pin, int to, int to_pin) {
  const Edit e = workflow_->connect(from, from_pin, to, to_pin, options_->style());
  const bool moved = e.ok() && to < from;
  const QString name = workflow_->nodes()[to].title;
  if (!apply(e, "Connecting", moved ? from : to))
    return false;
  if (moved)
    showNotice(name + " now runs after the step whose file it reads.", false);
  return true;
}

bool HubWidget::disconnectWire(int wire) {
  const Wire w = workflow_->wires()[wire];
  const Edit e = workflow_->disconnect(w);
  if (!apply(e, "Disconnecting", w.to))
    return false;
  for (const Pin &p : workflow_->nodes()[w.to].inputs)
    if (p.is_default)
      showNotice(QString("%1 now reads %2, which it takes if no file is set.").arg(workflow_->nodes()[w.to].command, p.file), false);
  return true;
}

void HubWidget::deleteSelected() {
  const QVector<int> steps = canvas_->selectedNodes();
  if (steps.isEmpty())
    return;
  Edit e = workflow_->removeStep(steps.last());
  for (int k = int(steps.size()) - 2; k >= 0 && e.ok(); k--)
    e = joinEdits(e, Workflow::fromText(e.text, catalog_).removeStep(steps[k]));
  apply(e, steps.size() == 1 ? QString("Deleting a Step") : QString("Deleting %1 Steps").arg(steps.size()),
        qMin(steps.first(), int(workflow_->nodes().size() - steps.size()) - 1));
}

bool HubWidget::selectedAreOff() const {
  const QVector<int> steps = canvas_->selectedNodes();
  return !steps.isEmpty() && std::all_of(steps.begin(), steps.end(), [this](int i) { return workflow_->nodes()[i].off; });
}

void HubWidget::switchSelected() {
  const QVector<int> steps = canvas_->selectedNodes();
  if (steps.isEmpty())
    return;
  const bool on = selectedAreOff();
  if (apply(workflow_->switchSteps(steps, on), QString(steps.size() == 1 ? "Switching a Step %1" : "Switching Steps %1").arg(on ? "On" : "Off"), -1))
    canvas_->selectNodes(steps);
}

int HubWidget::oneStep() {
  if (canvas_->selectedNodes().size() > 1)
    showNotice("Select a single step for this.");
  return canvas_->selectedNode();
}

void HubWidget::duplicateSelected() {
  const int node = oneStep();
  if (node >= 0)
    apply(workflow_->insertStep(node, workflow_->script().statements[workflow_->nodes()[node].statement].written()), "Duplicating a Step",
          node + 1);
}

bool HubWidget::moveSelected(int by) {
  const int node = oneStep();
  return node >= 0 && apply(workflow_->moveStep(node, node + by), "Moving a Step", node + by);
}

bool HubWidget::replaceSelected(const QString &text) {
  const int node = oneStep();
  return node >= 0 && apply(askNewNames(workflow_->replaceStep(node, text), node), "Editing a Step", node);
}

void HubWidget::editSelected() {
  const int node = oneStep();
  if (node < 0 || isRunning())
    return;
  bool ok = false;
  const QString text = QInputDialog::getMultiLineText(this, "Edit as Text", "The step as it is in the script:",
                                                      workflow_->script().statements[workflow_->nodes()[node].statement].text, &ok);
  if (ok)
    replaceSelected(text);
}

bool HubWidget::startZone(int node, const QString &name) {
  return node >= 0 && node < workflow_->nodes().size() && apply(workflow_->startZone(node, name), "Starting a Zone", node);
}

bool HubWidget::endZone(int node) {
  return node >= 0 && node < workflow_->nodes().size() && apply(workflow_->endZone(node), "Ending a Zone", node);
}

bool HubWidget::makeZone(int first, int last, const QString &name) {
  if (first < 0 || last < first || last >= workflow_->nodes().size())
    return false;
  Edit e = workflow_->startZone(first, name);
  if (e.ok()) {
    const Workflow now = Workflow::fromText(e.text, catalog_);
    if (const int zone = now.zoneOf(first); now.zones()[zone].last != last)
      e = now.zones()[zone].last < last ? Edit{{}, {}, QString("Step %1 is in another zone already.").arg(now.zones()[zone].last + 2)} : joinEdits(e, now.endZone(last));
  }
  return apply(e, "Making a Zone", first);
}

bool HubWidget::renameZone(int zone, const QString &name) {
  return zone >= 0 && zone < workflow_->zones().size() && apply(workflow_->renameZone(zone, name), "Renaming a Zone", -1);
}

bool HubWidget::removeZone(int zone) {
  return zone >= 0 && zone < workflow_->zones().size() && apply(workflow_->removeZone(zone), "Removing a Zone", -1);
}

bool HubWidget::suggestZones() {
  if (!apply(workflow_->suggestZones(), "Suggesting Zones", -1))
    return false;
  canvas_->fitAll();
  showNotice("Look at where the zones begin: this is a proposal from the kinds of work. Edit > Zones changes it.", false);
  return true;
}

void HubWidget::askStartZone() {
  const QVector<int> steps = canvas_->selectedNodes();
  if (isRunning() || steps.isEmpty()) {
    showNotice(isRunning() ? "The steps cannot be changed during a run." : "Select the step where the zone begins.");
    return;
  }
  const bool several = steps.size() > 1;
  if (steps.last() - steps.first() + 1 != steps.size()) {
    showNotice("A zone has steps that follow each other. Select them without a gap.");
    return;
  }
  bool ok = false;
  const QString name = QInputDialog::getItem(this, several ? "Zone of These Steps" : "Start Zone",
                                             several ? QString("Name of the zone with the steps %1 to %2:").arg(steps.first() + 1).arg(steps.last() + 1)
                                                     : QString("Name of the zone that begins with step %1.\nIt goes to the next zone or the end of the script; End Zone Here ends it before.").arg(steps.first() + 1),
                                             {"Preprocessing", "Editing and processing", "Gridding and plotting"}, 0, true, &ok);
  if (ok && several)
    makeZone(steps.first(), steps.last(), name);
  else if (ok)
    startZone(steps.first(), name);
}

void HubWidget::endZoneHere() {
  const QVector<int> steps = canvas_->selectedNodes();
  if (steps.isEmpty())
    showNotice("Select the step with which the zone ends.");
  else
    endZone(steps.last());
}

void HubWidget::askRenameZone(int zone) {
  if (isRunning() || zone < 0)
    return;
  bool ok = false;
  const QString name = QInputDialog::getText(this, "Rename Zone", "Name of the zone:", QLineEdit::Normal, workflow_->zones()[zone].name, &ok);
  if (ok)
    renameZone(zone, name);
}

int HubWidget::selectedZone() {
  const int zone = canvas_->selectedZone();
  if (zone < 0)
    showNotice(workflow_->zones().isEmpty() ? "The script has no zones yet. Edit > Zones > Suggest Zones makes a proposal."
                                            : "Select a step of the zone.");
  return zone;
}

void HubWidget::runZone(int zone, bool onward) {
  if (zone < 0 || zone >= workflow_->zones().size() || workflow_->zones()[zone].isEmpty())
    return;
  runSteps(stepRange(workflow_->zones()[zone].first, onward ? int(workflow_->nodes().size()) - 1 : workflow_->zones()[zone].last));
}

int HubWidget::filesOn(int *files) const {
  const SurveyCount c = countFiles(survey_->survey(), survey_->off());
  *files = c.files;
  return c.on;
}

void HubWidget::runSteps(const QVector<int> &steps, bool needed) {
  if (isRunning() || steps.isEmpty())
    return;
  int files = 0;
  const int on = filesOn(&files);
  if (!only_on_ || on == files)
    run(steps);
  else if (on == 0)
    showNotice("Not started. No file is on in Survey Files.");
  else
    runOnSelection(steps, needed);
}

void HubWidget::setOnlyOn(bool on) {
  only_on_ = on;
  updateFilesSwitch();
  updateRunButtons();
}

void HubWidget::updateFilesSwitch() {
  int files = 0;
  const int on = filesOn(&files);
  if (files > 0 && on == files && !survey_->survey().path.isEmpty()) // it was read
    only_on_ = false;
  use_all_->setText(QString("All %1 Files").arg(files));
  use_on_->setText(on == 1 ? QString("Only the File That Is On") : QString("Only the %1 Files That Are On").arg(on));
  use_all_->setChecked(!only_on_);
  use_on_->setChecked(only_on_);
  files_use_->setText(only_on_ ? QString("%1 of %2 files   ").arg(on).arg(files) : QString("All %1 files   ").arg(files)); // room for the arrow
  files_use_->setVisible(on < files);
  off_before_ = survey_->off();
}

void HubWidget::setSimple(bool on) {
  if (on != simple_) {
    simple_ = on;
    options_->setSimple(on);
    details_->setVisible(on);
    setDetails(details_->isChecked());
    if (on) { // only drawn in another way: nothing to save
      const bool moved = moved_;
      foldZones(true);
      canvas_->fitAll();
      moved_ = moved;
    }
    updateRunButtons();
    emit modeChanged();
    emit changed();
  }
  (on ? normal_ : advanced_)->setChecked(true);
}

/* the script and the output; the results are always there */
void HubWidget::setDetails(bool on) {
  details_->setChecked(on);
  for (QWidget *tab : {static_cast<QWidget *>(text_), static_cast<QWidget *>(output_)})
    tabs_->setTabVisible(tabs_->indexOf(tab), on || !simple_);
  if (simple_)
    tabs_->setCurrentWidget(on ? static_cast<QWidget *>(output_) : results_panel_);
}

void HubWidget::showTab(QWidget *tab) {
  if (simple_ && tab != results_panel_)
    setDetails(true);
  tabs_->setCurrentWidget(tab);
}

void HubWidget::foldZones(bool on) {
  for (int i = 0; i < workflow_->zones().size(); i++)
    canvas_->setFolded(i, on);
}

void HubWidget::showZoneMenu(QPoint global, int zone) {
  if (zone >= workflow_->zones().size())
    return;
  const Zone z = workflow_->zones()[zone];
  const bool can = !isRunning();
  QMenu menu;
  menu.addAction("Run This Zone", this, [this, zone] { runZone(zone, false); })->setEnabled(can);
  menu.addAction("Run This Zone and What Follows", this, [this, zone] { runZone(zone, true); })->setEnabled(can);
  menu.addSeparator();
  menu.addAction(z.folded ? "Unfold" : "Fold", this, [this, zone, z] { canvas_->setFolded(zone, !z.folded); });
  menu.addAction("Select Its Steps", this, [this, z] { canvas_->selectNodes(stepRange(z.first, z.last)); });
  if (simple_) {
    menu.exec(global);
    return;
  }
  menu.addSeparator();
  menu.addAction("Rename Zone...", this, [this, zone] { askRenameZone(zone); })->setEnabled(can);
  menu.addAction("Remove Zone (Keeps Its Steps)", this, [this, zone] { removeZone(zone); })->setEnabled(can);
  menu.exec(global);
}

void HubWidget::showMenu(QPoint global, QPointF at, int node, int wire) {
  QMenu menu;
  const bool can = !isRunning();
  const int several = int(canvas_->selectedNodes().size());
  if (node >= 0 && several > 1) {
    menu.addAction(QString("Run %1 Steps").arg(several), this, &HubWidget::runSelected)->setEnabled(can);
    menu.addAction(selectedAreOff() ? "Switch On" : "Switch Off", this, &HubWidget::switchSelected)->setEnabled(can);
    if (!simple_)
      menu.addAction("Zone of These Steps...", this, &HubWidget::askStartZone)->setEnabled(can);
    menu.addAction(QString("Delete %1 Steps").arg(several), this, &HubWidget::deleteSelected)->setEnabled(can);
  }
  else if (node >= 0) {
    menu.addAction("Run This Step", this, &HubWidget::runSelected)->setEnabled(can);
    menu.addAction("Run From Here", this, &HubWidget::runFromSelected)->setEnabled(can);
    menu.addSeparator();
    menu.addAction("Add Step Before...", this, &HubWidget::chooseStepBefore)->setEnabled(can);
    menu.addAction("Add Step After...", this, &HubWidget::chooseStep)->setEnabled(can);
    if (!simple_)
      menu.addAction("Duplicate", this, &HubWidget::duplicateSelected)->setEnabled(can);
    if (!simple_)
      menu.addAction("Edit as Text...", this, &HubWidget::editSelected)->setEnabled(can);
    menu.addSeparator();
    if (!simple_) {
      menu.addAction("Run Earlier", this, [this] { moveSelected(-1); })->setEnabled(can && node > 0);
      menu.addAction("Run Later", this, [this] { moveSelected(1); })->setEnabled(can && node + 1 < workflow_->nodes().size());
    }
    menu.addAction(selectedAreOff() ? "Switch On" : "Switch Off", this, &HubWidget::switchSelected)->setEnabled(can);
    menu.addSeparator();
    if (!simple_) {
      menu.addAction("Start Zone Here...", this, &HubWidget::askStartZone)->setEnabled(can);
      menu.addAction("End Zone Here", this, &HubWidget::endZoneHere)->setEnabled(can);
    }
    menu.addSeparator();
    menu.addAction("Delete Step", this, &HubWidget::deleteSelected)->setEnabled(can);
  }
  else {
    if (wire >= 0 && !workflow_->wires()[wire].isOrder())
      menu.addAction("Disconnect", this, [this, wire] { disconnectWire(wire); })->setEnabled(can);
    menu.addAction("Add Step Here...", this, [this, at] { chooseStepAt(&at, -1, -1); })->setEnabled(can);
  }
  menu.exec(global);
}

void HubWidget::setResult(int node, const NodeResult &result) {
  if (node < 0) // a step that is not in the script
    return;
  results_[node] = result;
  canvas_->setResult(node, result);
}

bool HubWidget::run(const QVector<int> &chosen) {
  if (isRunning())
    return false;
  other_.reset();
  places_.clear();
  about_.clear();
  return start(chosen);
}

bool HubWidget::runOnSelection(const QVector<int> &chosen, bool needed) {
  if (isRunning())
    return false;
  int files = 0;
  const int on = filesOn(&files);
  QVector<int> steps = chosen;
  std::sort(steps.begin(), steps.end());
  QSet<int> current;
  if (needed && history_.isOpen()) {
    checkFiles();
    for (int i = 0; i < results_.size(); i++)
      if (results_[i].state == NodeState::Done)
        current << i;
  }
  Selection s = selectFiles(*workflow_, steps, survey_->survey(), survey_->off(), folder_, current);
  if (!s.ok() || !writeDatalists(s, folder_, &s.error)) {
    output_->clear();
    output_->appendNote("Not started. " + s.error, kBad);
    showNotice("Not started. " + s.error);
    return false;
  }
  other_ = std::make_unique<Workflow>(Workflow::fromText(s.text, catalog_));
  places_.clear();
  about_ = QString("%1 of %2 files").arg(on).arg(files);
  const bool ok = start(s.steps);
  if (ok) {
    output_->appendNote("Runs only on the " + about_ + " that are on. Results get names of their own, with \"_selection\".", kCheck);
    for (const QString &note : s.notes)
      output_->appendNote(note, kCheck);
  }
  return ok;
}

/* the step that makes the grid on the map again */
int HubWidget::gridStep(bool *selection) const {
  const QString grid = map_->gridShown();
  for (int i = int(workflow_->nodes().size()) - 1; i >= 0 && !grid.isEmpty(); i--)
    for (const Pin &p : workflow_->nodes()[i].outputs) {
      const Node &n = workflow_->nodes()[i];
      if (n.off || p.in_survey || p.type != "grid" || !std::any_of(n.inputs.begin(), n.inputs.end(), [](const Pin &in) { return in.type == "datalist"; }))
        continue;
      const QString file = QDir::cleanPath(QDir(folder_).absoluteFilePath(p.file));
      *selection = selectionResults(file).contains(grid);
      if (*selection || file == grid)
        return i;
    }
  return -1;
}

/* the steps that draw a grid: they plot it, or run the plot script of a step before them */
QVector<int> HubWidget::plotSteps(int grid) const {
  QVector<int> found;
  for (int i : workflow_->dependents(grid)) {
    const Node &n = workflow_->nodes()[i];
    const bool plots = workOf(n) == Work::Show && n.description && !n.description->window &&
                       std::any_of(n.outputs.begin(), n.outputs.end(), [](const Pin &p) { return p.type == "script" || p.type == "plot"; });
    for (const Wire &w : workflow_->wires())
      if (!w.isOrder() && w.to == i && (w.from == grid || found.contains(w.from)) &&
          (plots || workflow_->nodes()[w.from].outputs[w.from_pin].type == "script")) {
        found << i;
        break;
      }
  }
  return found;
}

bool HubWidget::processFiles(const QStringList &files, bool grid) {
  if (isRunning() || files.isEmpty())
    return false;
  const QString name = "mbhub_runs/selection/edited.mb-1";
  Selection s;
  bool selection = false;
  int step = grid ? gridStep(&selection) : -1;
  QVector<int> plots = step >= 0 ? plotSteps(step) : QVector<int>();
  if (step >= 0 && selection) {
    s = selectFiles(*workflow_, QVector<int>{step} + plots, survey_->survey(), survey_->off(), folder_);
    if (!s.ok()) {
      plots.clear();
      s = selectFiles(*workflow_, {step}, survey_->survey(), survey_->off(), folder_);
    }
    plots.removeIf([&s](int i) { return !s.steps.contains(i); });
  }
  s.datalists << qMakePair(name, listOf(files, survey_->survey(), folder_ + "/mbhub_runs/selection"));
  if (!s.ok() || !writeDatalists(s, folder_, &s.error)) {
    showNotice("Not started. " + s.error);
    return false;
  }
  const Workflow base = Workflow::fromText(s.text.isEmpty() ? workflow_->text() : s.text, catalog_);
  const int count = int(base.nodes().size()), at = step >= 0 ? step : count;
  const Edit edit = base.insertStep(at - 1, "mbprocess --input=" + name);
  if (!edit.ok()) {
    showNotice("Not started. " + edit.error);
    return false;
  }
  other_ = std::make_unique<Workflow>(Workflow::fromText(edit.text, catalog_));
  places_ = edit.from;
  covered_ = -1;
  processing_ = at;
  if (history_.isOpen()) {
    const QVector<NodeResult> judged = history_.judge(*workflow_, files);
    int found = 0;
    for (int i = 0; i < judged.size(); i++) {
      const Node &n = workflow_->nodes()[i];
      if (n.off || n.command != "mbprocess")
        continue;
      found++;
      if (n.arguments.size() <= 1 && judged[i].state == NodeState::Done)
        covered_ = i;
    }
    if (found != 1)
      covered_ = -1;
  }
  about_ = files.size() == 1 ? QString("the edited file") : QString("the %1 edited files").arg(files.size());
  QVector<int> steps{at};
  if (step >= 0)
    steps << at + 1;
  for (int i : plots)
    steps << i + 1; // after the added one
  return start(steps);
}

/* the raw files among these that no program can edit yet: they have no statistics */
static QStringList notToEdit(const SurveyItem &item, const QStringList &files) {
  QStringList found;
  if (item.kind == SurveyItem::Kind::File && (item.state == FileState::Raw || item.state == FileState::Preprocessed) && files.contains(item.path) &&
      !QFileInfo::exists(item.path + ".inf"))
    found << item.path;
  for (const SurveyItem &i : item.items)
    found += notToEdit(i, files);
  return found;
}

void HubWidget::editFiles(const QStringList &files, const QString &editor) {
  const QString program = QStandardPaths::findExecutable(editor);
  QString error;
  Selection s;
  s.datalists << qMakePair(QString("mbhub_runs/selection/edit.mb-1"), listOf(files, survey_->survey(), folder_ + "/mbhub_runs/selection"));
  if (editor_)
    error = QFileInfo(editor_->program()).fileName() + " is still open. Close it first.";
  else if (isRunning())
    error = "Wait until the run has ended.";
  else if (program.isEmpty())
    error = editor + " was not found on this computer.";
  else if (s.datalists.first().second.isEmpty())
    error = "These files are not there.";
  else if (const QStringList raw = notToEdit(survey_->survey(), files); !raw.isEmpty()) {
    error = raw.size() == 1 ? QFileInfo(raw.first()).fileName() + " is a raw file, as it came from the sonar. " : QString("%1 of these are raw files, as they came from the sonar. ").arg(raw.size());
    error += QFileInfo::exists(preprocessedName(raw.first())) ? "Edit the preprocessed files instead: choose their datalist above the files, such as datalist.mb-1." : "They have to be preprocessed before they can be edited.";
  }
  if (!error.isEmpty() || !writeDatalists(s, folder_, &error)) {
    showNotice(error);
    return;
  }
  const auto first = std::find_if(files.begin(), files.end(), [](const QString &f) { return QFileInfo::exists(f); });
  const QString one = editor == "mbvelocitytool-qt" && first != files.end() ? *first : QString(); // it reads no list
  auto times = [files] {
    QHash<QString, qint64> t;
    for (const QString &f : files)
      for (const char *beside : {".esf", ".par", ".nve", ".svp"})
        t[f] = qMax(t.value(f), QFileInfo(f + beside).lastModified().toMSecsSinceEpoch());
    return t;
  };
  const QHash<QString, qint64> before = times();
  const QDateTime profile = QFileInfo(one + ".svp").lastModified();
  const QString folder = folder_;
  editor_ = new QProcess; // stays open if the Hub is closed
  editor_->setProcessChannelMode(QProcess::ForwardedChannels);
  editor_->setWorkingDirectory(folder);
  connect(editor_, &QProcess::errorOccurred, this, [this, editor](QProcess::ProcessError e) {
    if (e != QProcess::FailedToStart)
      return;
    showNotice(editor + " could not be started.");
    editor_->deleteLater();
    editor_ = nullptr;
  });
  connect(editor_, &QProcess::finished, this, [this, files, times, before, folder, one, profile] {
    editor_->deleteLater();
    editor_ = nullptr;
    checkFiles();
    const QHash<QString, qint64> now = times();
    QStringList changed;
    for (const QString &f : files)
      if (now[f] != before[f])
        changed << f;
    if (changed.isEmpty() || folder != folder_)
      return;
    if (!one.isEmpty() && files.size() > 1 && QFileInfo(one + ".svp").lastModified() != profile)
      QTimer::singleShot(0, this, [this, one, files] { askProfile(one, files); });
    else
      emit editorClosed(changed);
  });
  if (one.isEmpty()) {
    editor_->start(program, {"-I", "mbhub_runs/selection/edit.mb-1"});
    return;
  }
  int format = 0;
  std::function<void(const SurveyItem &)> look = [&](const SurveyItem &i) {
    if (i.kind == SurveyItem::Kind::File && i.path == one)
      format = i.format;
    for (const SurveyItem &k : i.items)
      look(k);
  };
  look(survey_->survey());
  editor_->start(program, {"-F", QString::number(format), "-I", one});
  if (files.size() > 1)
    showNotice(QString("%1 opens one file, %2. If you save a profile there, the Hub asks whether to use it for the other %3 too.")
                   .arg(editor, QFileInfo(one).fileName(), files.size() == 2 ? QString("file") : QString("%1 files").arg(files.size() - 1)), false);
}

/* as mbset does it for a datalist: the profile, and how mbvelocitytool-qt wants it used */
void HubWidget::askProfile(const QString &from, const QStringList &files) {
  const QString name = QFileInfo(from).fileName();
  QStringList arguments{"-I", "mbhub_runs/selection/edit.mb-1"};
  QFile par(from + ".par");
  if (par.open(QIODevice::ReadOnly))
    for (const QString &line : QString::fromUtf8(par.readAll()).split('\n'))
      for (const char *key : {"SVPMODE", "ANGLEMODE", "SOUNDSPEEDREF"})
        if (line.section(' ', 0, 0) == key)
          arguments << QString("-P%1:%2").arg(key, line.section(' ', 1).trimmed());
  Selection s;
  s.datalists << qMakePair(arguments[1], listOf(files, survey_->survey(), folder_ + "/mbhub_runs/selection"));
  QString error;
  arguments << "-PSVPFILE:" + from + ".svp";
  QMessageBox box(QMessageBox::Question, "Sound Speed", "Use the sound speed profile of " + name + " for the other " +
                  (files.size() == 2 ? QString("file") : QString("%1 files").arg(files.size() - 1)) + " too?", QMessageBox::NoButton, this);
  QPushButton *all = box.addButton("Use for All", QMessageBox::AcceptRole);
  box.addButton("Only " + name, QMessageBox::RejectRole);
  box.setDefaultButton(all);
  box.exec();
  if (box.clickedButton() == all && writeDatalists(s, folder_, &error)) {
    auto *set = new QProcess(this);
    set->setWorkingDirectory(folder_);
    const QString folder = folder_;
    auto end = [this, set, files, folder](bool ok) {
      set->deleteLater();
      checkFiles();
      if (!ok)
        showNotice("mbset could not set the profile for these files.");
      else if (folder == folder_)
        emit editorClosed(files);
    };
    connect(set, &QProcess::errorOccurred, this, [end](QProcess::ProcessError e) {
      if (e == QProcess::FailedToStart)
        end(false);
    });
    connect(set, &QProcess::finished, this, [end](int code, QProcess::ExitStatus status) { end(code == 0 && status == QProcess::NormalExit); });
    set->start(QStandardPaths::findExecutable("mbset"), arguments);
    return;
  }
  if (!error.isEmpty())
    showNotice(error);
  emit editorClosed({from});
}

void HubWidget::askProcess(const QStringList &files) {
  const QString what = files.size() == 1 ? QString("One file was edited.") : QString("%1 files were edited.").arg(files.size());
  if (isRunning()) {
    if (edited_in_ != folder_)
      edited_.clear();
    edited_in_ = folder_;
    for (const QString &f : files)
      if (!edited_.contains(f))
        edited_ << f;
    showNotice(what + (after_edit_ == AfterEdit::Ask ? " The Hub asks what to do when the run has ended." : " This goes on when the run has ended."), false);
    return;
  }
  bool selection = false;
  const bool grid = gridStep(&selection) >= 0;
  if (after_edit_ != AfterEdit::Ask) {
    const bool both = grid && after_edit_ == AfterEdit::ProcessAndGrid;
    if (processFiles(files, both))
      showNotice(what + (both ? " Processing and making the grid again." : " Processing.") + " The menu Run > After Editing changes this.", false);
    return;
  }
  QMessageBox box(QMessageBox::Question, "Edited Files", what + (files.size() == 1 ? " Process it now?" : " Process them now?"), QMessageBox::NoButton, this);
  if (grid)
    box.setInformativeText("The grid on the map, " + QFileInfo(map_->gridShown()).fileName() +
                           (plotSteps(gridStep(&selection)).isEmpty() ? ", can be made again as well." : ", and its plots can be made again as well."));
  QPushButton *both = grid ? box.addButton("Process and Grid", QMessageBox::AcceptRole) : nullptr;
  QPushButton *process = box.addButton(grid ? "Process Only" : "Process", grid ? QMessageBox::ActionRole : QMessageBox::AcceptRole);
  box.addButton("Not Now", QMessageBox::RejectRole);
  box.setDefaultButton(both ? both : process);
  auto *always = new QCheckBox("Do this without asking while this script is open");
  always->setToolTip("Until you open another script, change the working folder or close the Hub.\nRun > After Editing changes it before.");
  box.setCheckBox(always);
  box.exec();
  if (!box.clickedButton() || (box.clickedButton() != both && box.clickedButton() != process))
    return;
  if (always->isChecked()) // without a grid to make, "Process" is no choice against it
    setAfterEdit(box.clickedButton() == both || !grid ? AfterEdit::ProcessAndGrid : AfterEdit::Process);
  processFiles(files, box.clickedButton() == both);
}

void HubWidget::setAfterEdit(AfterEdit what) {
  if (what == after_edit_)
    return;
  after_edit_ = what;
  emit afterEditChanged();
}

QString HubWidget::runProgress() const {
  if (!isRunning())
    return {};
  const qint64 s = run_clock_.elapsed() / 1000;
  return QString("Running... %1 of %2 done%3. Time elapsed: %4:%5:%6")
      .arg(run_done_ == 1 ? QString("1 step") : QString("%1 steps").arg(run_done_)).arg(run_total_).arg(run_failed_ > 0 ? QString(", %1 failed").arg(run_failed_) : QString())
      .arg(s / 3600, 2, 10, QChar('0')).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
}

bool HubWidget::start(const QVector<int> &chosen) {
  QString error;
  const Workflow &w = running();
  const QString all_the_same = simple_ && stop_at_error_->isHidden() ? QString() : QString(" To run it all the same, untick \"Stop at the first error\".");
  QVector<int> steps;
  for (int i : chosen)
    if (!w.nodes()[i].off)
      steps << i;
  if (steps.isEmpty() && !chosen.isEmpty()) {
    showNotice(chosen.size() == 1 ? "This step is switched off." : "These steps are switched off.");
    return false;
  }
  output_->clear();
  if (!otherShell(w.text()).isEmpty()) {
    const QString problem = shellProblem(w.text());
    output_->appendNote(problem, kBad);
    if (stop_at_error_->isChecked()) {
      showNotice("Not started. " + problem + all_the_same);
      output_->appendNote("Not started.", kBad);
      return false;
    }
  }
  QStringList problems, reasons;
  QVector<int> wrong;
  for (int i : steps) {
    const QHash<int, QString> values = w.problems(i);
    QStringList found;
    for (int k = 0; k < w.nodes()[i].arguments.size(); k++)
      if (values.contains(k))
        found << values[k];
    found += w.missingFiles(i, steps, folder_);
    if (found.isEmpty())
      continue;
    wrong << i;
    reasons << found.first();
    for (const QString &f : found) {
      problems << QString("Step %1, %2: %3.").arg(i + 1).arg(w.nodes()[i].command, f);
      output_->appendNote(problems.last(), kBad);
    }
  }
  if (!wrong.isEmpty() && stop_at_error_->isChecked()) {
    for (int i = 0; i < wrong.size(); i++) {
      NodeResult bad;
      bad.state = NodeState::Failed;
      bad.message = "was not started: " + reasons[i];
      setResult(placeOf(wrong[i]), bad);
    }
    const QString more = problems.size() > 1 ? QString(" (and %1 more, see Output)").arg(problems.size() - 1) : QString();
    showNotice("Not started. " + problems.first() + more + all_the_same);
    output_->appendNote("Not started.", kBad);
    canvas_->selectNode(placeOf(wrong.first()));
    updateRunButtons();
    return false;
  }
  showNotice({}); // the tab stays: the running line is marked in both
  changed_only_ = false;
  runner_->setHoldsPlots(holds_plots_);
  readable_.clear();
  read_instead_.clear();
  QHash<int, QString> other_texts;
  if (!readsBlanks())
    for (int i : steps)
      if (const ReadableStep r = readableStep(w, i); !r.text.isEmpty()) {
        readable_[i] = r;
        other_texts[i] = r.text;
      }
  runner_->setOtherTexts(other_texts, [this](int i) {
    if (!writeReadable(readable_[i], folder_))
      return false;
    read_instead_ << i;
    const QString note = "Reads " + readable_[i].datalists.first().second + " instead of " + readable_[i].datalists.first().first +
                         ", with the same files: this version of MB-System leaves out files with a blank in their path. Outside of the Hub it does so.";
    output_->appendNote(note, kCheck);
    if (record_.isOpen())
      record_.note("(" + note + ")\n");
    return true;
  });
  keepGrids(steps);
  run_total_ = int(steps.size());
  run_done_ = run_failed_ = 0;
  run_clock_.start();
  const bool ok = runner_->start(w, steps, folder_, stop_at_error_->isChecked(), &error);
  if (ok) {
    output_->appendNote("Working folder: " + folder_);
    if (history_.isOpen() && !record_.begin(w, steps, folder_, path_, &error, places_))
      output_->appendNote("No record of this run is kept. " + error, kCheck);
    NodeResult waiting;
    waiting.state = NodeState::Waiting;
    run_steps_.clear();
    for (int i : steps)
      if (placeOf(i) >= 0)
        run_steps_ << placeOf(i);
    for (int i : steps)
      setResult(placeOf(i), waiting);
  }
  else
    output_->appendNote("Not started. " + error, kBad);
  updateRunButtons();
  emit runChanged();
  return ok;
}

/* one earlier version of each grid that the steps make, for the map of the changes */
void HubWidget::keepGrids(const QVector<int> &steps) {
  constexpr qint64 kMost = 500000000; // a larger one would hold up the run
  kept_grids_.clear();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  for (int i : steps)
    for (const Pin &p : running().nodes()[i].outputs) {
      const QString grid = QDir::cleanPath(QDir(folder_).absoluteFilePath(p.file)), kept = earlierGrid(grid, folder_);
      const QFileInfo info(grid);
      if (p.type != "grid" || p.in_survey || !info.isFile() || info.size() == 0 || info.size() > kMost)
        continue;
      QDir().mkpath(QFileInfo(kept).path());
      QFile::remove(kept + ".new");
      if (QFile::copy(grid, kept + ".new"))
        kept_grids_[i] << grid;
      else
        QFile::remove(kept + ".new"); // a full disk: the run is more important
    }
  QApplication::restoreOverrideCursor();
}

void HubWidget::undo() {
  if (!isRunning())
    undo_->undo();
}

void HubWidget::redo() {
  if (!isRunning())
    undo_->redo();
}

void HubWidget::runNow() {
  const QVector<int> all = stepRange(0, int(workflow_->nodes().size()) - 1);
  if (only_on_ || !history_.isOpen()) // what is out of date is known for all files, and from the records
    runSteps(all, true);
  else
    runChangedSteps();
}

void HubWidget::runAll() { runSteps(stepRange(0, int(workflow_->nodes().size()) - 1)); }

void HubWidget::runFromSelected() {
  if (oneStep() >= 0)
    runSteps(stepRange(canvas_->selectedNode(), int(workflow_->nodes().size()) - 1));
}

void HubWidget::runChangedSteps() {
  if (isRunning())
    return;
  checkFiles();
  const QVector<int> steps = History::toRun(*workflow_, results_);
  if (steps.isEmpty()) {
    int files = 0;
    const int on = filesOn(&files);
    if (on < files)
      showNotice(QString("All results are up to date, made from all %1 files. To use only the %2 on, choose this in the list beside Run.")
                     .arg(files).arg(on == 1 ? QString("one that is") : QString("%1 that are").arg(on)), false);
    else
      showNotice("All results are up to date. The arrow beside Run runs the steps all the same.", false);
    return;
  }
  QStringList why;
  for (int i : steps)
    why << QString("Step %1, %2: %3").arg(i + 1).arg(workflow_->nodes()[i].title, results_[i].state == NodeState::None ? "was changed or has not run"
                                                   : results_[i].message.isEmpty() ? "is out of date" : results_[i].message);
  if (run(steps)) {
    changed_only_ = true;
    output_->appendNote(why.join('\n'));
  }
}

void HubWidget::setKeepsRecords(bool on) {
  if (isRunning() || on == keeps_)
    return;
  keeps_ = on;
  setFolder(folder_);
}

QString HubWidget::lastRecord() const {
  const QStringList l = QDir(recordFolder(folder_)).entryList({"*.txt"}, QDir::Files, QDir::Time);
  return l.isEmpty() ? QString() : recordFolder(folder_) + '/' + l.first();
}

void HubWidget::checkFiles() {
  if (isRunning() || results_.size() != workflow_->nodes().size())
    return;
  if (history_.isOpen()) {
    const QVector<NodeResult> judged = history_.judge(*workflow_);
    for (int i = 0; i < judged.size(); i++) {
      const NodeResult &old = results_[i];
      if (old.state == NodeState::Failed && old.message.startsWith("was not started"))
        continue; // still to be corrected
      NodeResult r = judged[i];
      if (r.state == NodeState::None && old.state != NodeState::None && !workflow_->nodes()[i].off) {
        r.state = NodeState::Outdated;
        r.message = "was changed after it ran";
      }
      if (r.state != old.state || r.message != old.message || r.follows != old.follows || r.milliseconds != old.milliseconds)
        setResult(i, r);
    }
  }
  findLocksLater();
  updateRunButtons();
  showFiles();
  survey_->refresh();
}

/* on an external disk this may take seconds: not in the thread of the window */
void HubWidget::findLocksLater() {
  if (!open_ || folder_ == QDir::homePath()) {
    locks_->hide();
    return;
  }
  find_again_ = finding_locks_;
  if (finding_locks_)
    return;
  finding_locks_ = true;
  lock_pool_.start([this, folder = folder_, files = lockedFiles(survey_->survey())] {
    const qsizetype locks = findLocks(folder, files).size();
    QMetaObject::invokeMethod(this, [this, folder, locks] {
      finding_locks_ = false;
      if (folder == folder_) {
        locks_->setText(locks == 1 ? QString("Remove 1 Lock...") : QString("Remove %1 Locks...").arg(locks));
        locks_->setVisible(locks > 0);
      }
      if (find_again_ || folder != folder_)
        findLocksLater();
    }, Qt::QueuedConnection);
  });
}

void HubWidget::showFiles() {
  const QVector<EarlierResult> earlier = history_.isOpen() ? history_.results() : QVector<EarlierResult>();
  if (map_->isVisible()) {
    QStringList grids;
    QHash<QString, QString> notes;
    for (const ResultFile &f : resultsOf(*workflow_, folder_, earlier))
      if (const QString &g = f.paths.first(); (g.endsWith(".grd") || g.endsWith(".nc")) && !grids.contains(g)) {
        grids << g;
        if (f.node < 0)
          notes[g] = f.note();
      }
    QHash<QString, QString> before;
    for (const QString &g : grids)
      if (const QString kept = earlierGrid(g, folder_); QFileInfo(kept).size() > 0)
        before[g] = kept;
    map_->setGrids(grids, before, notes);
  }
  if (tabs_->currentWidget() == results_panel_)
    results_panel_->refresh(*workflow_, results_, folder_, earlier);
}

void HubWidget::removeLocks() {
  if (isRunning())
    return;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  const QVector<LockFile> locks = findLocks(folder_, lockedFiles(survey_->survey()));
  QApplication::restoreOverrideCursor();
  if (locks.isEmpty()) {
    showNotice("There are no lock files in the working folder or beside the files of the survey.", false);
    checkFiles();
    return;
  }
  QStringList list;
  bool running = false;
  for (const LockFile &l : locks) {
    running = running || l.running;
    if (list.size() < 12)
      list << describe(l);
  }
  if (locks.size() > list.size())
    list << QString("and %1 more").arg(locks.size() - list.size());
  QMessageBox box(running ? QMessageBox::Warning : QMessageBox::Question, "Remove Locks",
                  running ? "Close the programs that use these files first. Without the lock two programs could change the same file."
                          : "Remove these locks? Do this only if no program, here or on another computer, works on the files.",
                  QMessageBox::Cancel, this);
  box.setInformativeText(list.join('\n'));
  QPushButton *remove = box.addButton(running ? "Remove All the Same" : "Remove", QMessageBox::AcceptRole);
  box.setDefaultButton(QMessageBox::Cancel);
  box.exec();
  if (box.clickedButton() != remove)
    return;
  int gone = 0;
  for (const LockFile &l : locks)
    gone += QFile::remove(l.path);
  locks_->setVisible(gone < locks.size());
  checkFiles();
  showNotice(gone == locks.size() ? (gone == 1 ? QString("1 lock file was removed.") : QString("%1 lock files were removed.").arg(gone))
                                  : QString("%1 of %2 lock files could not be removed.").arg(locks.size() - gone).arg(locks.size()),
             gone != locks.size());
}

void HubWidget::runSelected() {
  if (!canvas_->selectedNodes().isEmpty())
    runSteps(canvas_->selectedNodes());
}

void HubWidget::stop() { runner_->stop(); }

void HubWidget::updateRunButtons() {
  const bool running = isRunning(), can = !running && !workflow_->nodes().isEmpty();
  const bool selected = canvas_->selectedNode() >= 0;
  run_->setEnabled(can);
  run_all_->setEnabled(can);
  files_use_->setEnabled(!running);
  add_step_->setEnabled(open_ && !running);
  run_from_->setEnabled(can && selected);
  const int several = int(canvas_->selectedNodes().size());
  run_one_->setText(several > 1 ? QString("Run %1 Steps").arg(several) : QString("Run This Step"));
  run_one_->setEnabled(can && several > 0);
  const qsizetype changed_steps = running || results_.size() != workflow_->nodes().size() ? 0 : History::toRun(*workflow_, results_).size();
  QStringList starts;
  for (int i = 0; i < results_.size() && !running; i++)
    if (results_[i].state == NodeState::Outdated && !results_[i].follows && starts.size() < 12)
      starts << QString("Step %1, %2: %3").arg(i + 1).arg(workflow_->nodes()[i].title, results_[i].message.isEmpty() ? "out of date" : results_[i].message);
  const bool some = !only_on_ && history_.isOpen() && changed_steps > 0 && changed_steps < std::count_if(workflow_->nodes().begin(), workflow_->nodes().end(), [](const Node &n) { return !n.off; });
  run_->setText(some ? QString("Run %1 Changed").arg(changed_steps) : QString("Run"));
  run_->setIcon(some ? QIcon(clock_) : QIcon());
  run_->setToolTip(only_on_ ? QString("Runs all steps on the files that are on")
                   : !history_.isOpen() ? QString("Runs all steps")
                   : "Runs what is needed: the steps that were changed, have not run, failed or are out of date,\nbecause a file they read or a step before them is newer. The arrow has more ways to run." +
                         (starts.isEmpty() ? QString() : "\n\nIt started here:\n" + starts.join('\n')));
  change_folder_->setVisible(!simple_);
  stop_at_error_->setVisible(!simple_ || !stop_at_error_->isChecked()); // what is in use stays in view
  locks_->setEnabled(!running);
  stop_->setEnabled(running);
  change_folder_->setEnabled(!running);
  stop_at_error_->setEnabled(!running);
  options_->setEditable(!running);
  canvas_->setZonesRun(can);
  output_->setInputEnabled(running);
  survey_->setRunning(running);
}

void HubWidget::showNode(int node) {
  if (node >= 0 && !text_->hasFocus() && running_node_ < 0) {
    const Statement &s = workflow_->script().statements[workflow_->nodes()[node].statement];
    text_->setTextCursor(QTextCursor(text_->document()->findBlockByNumber(s.first_line - 1)));
    text_->centerCursor();
  }
  markLines();
  options_->showNode(workflow_.get(), node, int(canvas_->selectedNodes().size()));
  updateRunButtons();
  results_panel_->selectNode(node);
}

void HubWidget::markLines() {
  QList<QTextEdit::ExtraSelection> marks;
  auto mark = [&](int node, const QColor &color) {
    if (node < 0 || node >= workflow_->nodes().size())
      return;
    const Statement &s = workflow_->script().statements[workflow_->nodes()[node].statement];
    for (int l = s.first_line; l <= s.last_line; l++) {
      QTextEdit::ExtraSelection e;
      e.format.setProperty(QTextFormat::FullWidthSelection, true);
      e.format.setBackground(color);
      e.cursor = QTextCursor(text_->document()->findBlockByNumber(l - 1));
      marks << e;
    }
  };
  QColor selected = palette().color(QPalette::Highlight);
  selected.setAlpha(running_node_ < 0 ? 80 : 30); // the running step stands out
  for (int i : canvas_->selectedNodes())
    if (i != running_node_)
      mark(i, selected);
  mark(running_node_, kRunningLine);
  text_->setExtraSelections(marks);
}

void HubWidget::setRunningNode(int node) {
  running_node_ = node;
  markLines();
  if (node < 0 || !canvas_->followsRun())
    return;
  /* only the view moves, not the cursor or what the person has selected */
  const Statement &s = workflow_->script().statements[workflow_->nodes()[node].statement];
  QScrollBar *bar = text_->verticalScrollBar(); // counts lines
  const int lines = text_->viewport()->height() / qMax(1, text_->fontMetrics().lineSpacing());
  if (s.first_line - 1 < bar->value() || s.last_line > bar->value() + lines)
    bar->setValue(qMin(s.first_line - 1, (s.first_line + s.last_line - 1 - lines) / 2));
}

} // namespace hub
