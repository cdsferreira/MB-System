/*--------------------------------------------------------------------
 *    The MB-system:  hub_window.cc  26/12/2026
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

#include "hub_window.h"

#include <memory>

#include <QTimer>
#include <QLocale>
#include <QCoreApplication>
#include <QCloseEvent>
#include <QActionGroup>
#include <QDesktopServices>
#include <QDir>
#include <QStackedWidget>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QStatusBar>
#include <QSlider>
#include <QUndoStack>
#include <QUrl>

#include "hub_canvas.h"
#include "hub_map.h"
#include "hub_options.h"
#include "hub_results.h"
#include "hub_start.h"
#include "hub_survey.h"
#include "hub_theme.h"
#include "hub_template_dialog.h"
#include "hub_tree.h"
#include "hub_widget.h"
#include "mb_define.h"

namespace hub {

/* MBHUB_SETTINGS: a file to use instead of the person's settings, for tests */
static std::unique_ptr<QSettings> settings() {
  const QString file = qEnvironmentVariable("MBHUB_SETTINGS");
  return file.isEmpty() ? std::make_unique<QSettings>("MB-System", "mbhub") : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

constexpr int kPanels = 2; // another number when there are other panels: the places kept before do not count

HubWindow::HubWindow(QWidget *parent) : QMainWindow(parent), hub_(new HubWidget), start_(new StartPage), pages_(new QStackedWidget) {
  pages_->addWidget(hub_);
  pages_->addWidget(start_);
  setCentralWidget(pages_);
  setAcceptDrops(true);
  watchProgram(QCoreApplication::applicationFilePath());
  auto *again = new QTimer(this);
  connect(again, &QTimer::timeout, this, &HubWindow::checkProgram);
  again->start(15000);
  resize(1440, 900);
  files_ = new QDockWidget("Survey Files", this);
  files_->setObjectName("survey"); // for saveState()
  files_->setWidget(hub_->survey());
  files_->setAttribute(Qt::WA_MacAlwaysShowToolWindow); // on another screen it stays when other programs are used
  hub_->survey()->show();
  addDockWidget(Qt::LeftDockWidgetArea, files_);
  map_ = new QDockWidget("Survey Map", this);
  map_->setObjectName("map");
  map_->setWidget(hub_->map());
  map_->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
  hub_->map()->setBackground(settings()->value("mapBackground").toString());
  hub_->map()->setLineColors(LineColors(qBound(0, settings()->value("lineColors").toInt(), 4)));
  connect(hub_->map(), &MapPanel::lineColorsChanged, this, [](LineColors c) { settings()->setValue("lineColors", int(c)); });
  hub_->map()->setEqualized(settings()->value("equalizedGreys").toBool());
  connect(hub_->map(), &MapPanel::equalizedChanged, this, [](bool on) { settings()->setValue("equalizedGreys", on); });
  connect(hub_->map(), &MapPanel::backgroundChanged, this, [](const QString &grid) { settings()->setValue("mapBackground", grid); });
  hub_->map()->show();
  connect(hub_, &HubWidget::mapWanted, map_, [this] {
    map_->show();
    map_->raise();
  });
  addDockWidget(Qt::LeftDockWidgetArea, map_);
  splitDockWidget(files_, map_, Qt::Vertical);
  resizeDocks({files_, map_}, {380, 380}, Qt::Horizontal);
  resizeDocks({files_, map_}, {400, 400}, Qt::Vertical);

  QMenu *file = menuBar()->addMenu("&File");
  QAction *to_start = file->addAction("Start &Page", QKeySequence("Ctrl+Shift+H"), this, [this] { showStart(); });
  file->addAction("&New Script", QKeySequence::New, this, [this] {
    if (mayLeave())
      hub_->newScript();
  });
  file->addAction("New from &Template...", QKeySequence("Ctrl+Shift+N"), this, [this] {
    if (!mayLeave())
      return;
    TemplateDialog dialog(this);
    if (dialog.exec() == QDialog::Accepted)
      hub_->newScript(dialog.script());
  });
  file->addAction("&Open Script...", QKeySequence::Open, this, &HubWindow::askOpen);
  QMenu *former = file->addMenu("Open &Recent");
  connect(former, &QMenu::aboutToShow, this, [this, former] {
    former->clear();
    for (const QString &p : recent())
      if (QFileInfo(p).isFile())
        former->addAction(QFileInfo(p).fileName() + "  (" + QDir::toNativeSeparators(QFileInfo(p).path()) + ")", this, [this, p] {
          if (mayLeave())
            open(p);
        });
    if (former->isEmpty())
      former->addAction("None yet")->setEnabled(false);
  });
  QAction *save_action = file->addAction("&Save", QKeySequence::Save, this, [this] { save(hub_->path()); });
  QAction *save_as = file->addAction("Save &As...", QKeySequence::SaveAs, this, &HubWindow::saveAs);
  QAction *as_template = file->addAction("Save as Te&mplate...", this, [this] {
    TemplateEditor(newTemplate(hub_->workflow().text()), this).exec();
  });
  QAction *survey = file->addAction("&Use for Another Survey...", this, &HubWindow::useForAnotherSurvey);
  QAction *image = file->addAction("&Export Image...", this, &HubWindow::exportImage);
  file->addSeparator();
  file->addAction("&Quit", QKeySequence::Quit, this, &QWidget::close);

  QMenu *edit = menuBar()->addMenu("&Edit");
  QAction *undo = edit->addAction("&Undo", hub_, &HubWidget::undo);
  undo->setShortcut(QKeySequence::Undo);
  QAction *redo = edit->addAction("&Redo", hub_, &HubWidget::redo);
  redo->setShortcut(QKeySequence::Redo);
  edit->addSeparator();
  QAction *add = edit->addAction("Add &Step...", QKeySequence("Ctrl+E"), hub_, &HubWidget::chooseStep);
  QAction *before = edit->addAction("Add Step &Before...", QKeySequence("Ctrl+Shift+E"), hub_, &HubWidget::chooseStepBefore);
  QAction *twice = edit->addAction("&Duplicate Step", QKeySequence("Ctrl+D"), hub_, &HubWidget::duplicateSelected);
  QAction *as_text = edit->addAction("Edit Step as &Text...", hub_, &HubWidget::editSelected);
  QAction *earlier = edit->addAction("Run Step &Earlier", QKeySequence("Ctrl+Up"), hub_, [this] { hub_->moveSelected(-1); });
  QAction *later = edit->addAction("Run Step &Later", QKeySequence("Ctrl+Down"), hub_, [this] { hub_->moveSelected(1); });
  QAction *off = edit->addAction("Switch Steps &Off or On", QKeySequence("Ctrl+/"), hub_, &HubWidget::switchSelected);
  QAction *remove = edit->addAction("Dele&te Steps", hub_, &HubWidget::deleteSelected); // also the Delete key on the canvas

  edit->addSeparator();
  QMenu *zones = edit->addMenu("&Zones");
  zones->addAction("&Suggest Zones", hub_, &HubWidget::suggestZones);
  zones->addAction("Start &Zone Here...", hub_, &HubWidget::askStartZone);
  zones->addAction("&End Zone Here", hub_, &HubWidget::endZoneHere);
  zones->addAction("&Rename Zone...", hub_, [this] { hub_->askRenameZone(hub_->selectedZone()); });
  zones->addAction("Re&move Zone (Keeps Its Steps)", hub_, [this] { hub_->removeZone(hub_->selectedZone()); });

  QMenu *run = menuBar()->addMenu("&Run");
  QAction *now = run->addAction("&Run", QKeySequence("Ctrl+R"), hub_, &HubWidget::runNow);
  QAction *all = run->addAction("Run &All Steps", QKeySequence("Ctrl+Shift+T"), hub_, &HubWidget::runAll);
  QAction *from = run->addAction("Run &From Here", QKeySequence("Ctrl+Shift+R"), hub_, &HubWidget::runFromSelected);
  QAction *one = run->addAction("Run Selec&ted Steps", QKeySequence("Ctrl+T"), hub_, &HubWidget::runSelected);
  QAction *zone = run->addAction("Run &Zone", QKeySequence("Ctrl+B"), hub_, [this] { hub_->runZone(hub_->selectedZone(), false); });
  QAction *onward = run->addAction("Run Zone and What Follo&ws", hub_, [this] { hub_->runZone(hub_->selectedZone(), true); });
  run->addSeparator();
  QAction *stop = run->addAction("&Stop", QKeySequence("Ctrl+."), hub_, &HubWidget::stop);
  run->addSeparator();
  QAction *keep = run->addAction("&Keep Records of Runs");
  keep->setToolTip("In the folder mbhub_runs inside of the working folder");
  keep->setCheckable(true);
  keep->setChecked(settings()->value("keepRecords", true).toBool());
  hub_->setKeepsRecords(keep->isChecked());
  connect(keep, &QAction::toggled, this, [this](bool on) {
    hub_->setKeepsRecords(on);
    settings()->setValue("keepRecords", on);
  });
  QSlider *size = hub_->results()->sizeSlider();
  size->setValue(settings()->value("thumbnailSize", size->value()).toInt());
  connect(size, &QSlider::sliderReleased, this, [size] { settings()->setValue("thumbnailSize", size->value()); });
  QAction *plots = run->addAction("&Open Plots During Runs");
  plots->setCheckable(true);
  plots->setChecked(settings()->value("openPlots", false).toBool());
  hub_->setHoldsPlots(!plots->isChecked());
  connect(plots, &QAction::toggled, this, [this](bool on) {
    hub_->setHoldsPlots(!on);
    settings()->setValue("openPlots", on);
  });
  QAction *last = run->addAction("Show &Last Record", this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(hub_->lastRecord())); });
  connect(run, &QMenu::aboutToShow, this, [this, last] { last->setEnabled(!hub_->isRunning() && !hub_->lastRecord().isEmpty()); });
  connect(run, &QMenu::aboutToHide, this, [last] { last->setEnabled(true); }); // Qt needs it while the click is handled
  QAction *unlock = run->addAction("Remove Loc&ks...", hub_, &HubWidget::removeLocks);

  /* files with new edits */
  QMenu *after = run->addMenu("After &Editing");
  auto *choice = new QActionGroup(this);
  for (const auto &[what, text] : {std::pair(HubWidget::AfterEdit::Ask, "&Ask"), std::pair(HubWidget::AfterEdit::ProcessAndGrid, "Process and Make the &Grid Again"),
                                   std::pair(HubWidget::AfterEdit::Process, "&Process Only")}) {
    QAction *a = after->addAction(text, this, [this, what = what] { hub_->setAfterEdit(what); });
    a->setCheckable(true);
    a->setData(int(what));
    choice->addAction(a);
  }
  auto show_after = [this, choice] {
    for (QAction *a : choice->actions())
      a->setChecked(a->data().toInt() == int(hub_->afterEdit()));
  };
  show_after();
  connect(hub_, &HubWidget::afterEditChanged, this, show_after); // not kept in the settings: each start asks
  settings()->remove("afterEditing");

  QMenu *view = menuBar()->addMenu("&View");
  view->addAction("&Fit to Window", QKeySequence("Ctrl+0"), this, [this] { hub_->canvas()->fitAll(); });
  QAction *arrange = view->addAction("&Arrange Nodes", QKeySequence("Ctrl+L"), this, [this] {
    hub_->canvas()->arrange();
    hub_->canvas()->fitAll();
  });
  view->addSeparator();
  QAction *fold = view->addAction("Fol&d All Zones", hub_, [this] { hub_->foldZones(true); });
  QAction *unfold = view->addAction("&Unfold All Zones", hub_, [this] { hub_->foldZones(false); });
  view->addSeparator();
  QAction *survey_files = files_->toggleViewAction();
  survey_files->setText("&Survey Files");
  survey_files->setShortcut(QKeySequence("Ctrl+Shift+F"));
  view->addAction(survey_files);
  QAction *survey_map = map_->toggleViewAction();
  survey_map->setText("Survey &Map");
  survey_map->setShortcut(QKeySequence("Ctrl+Shift+M"));
  view->addAction(survey_map);
  QMenu *lines = view->addMenu("&Colour of Survey Lines");
  lines->setToolTipsVisible(true);
  auto *line_colors = new QActionGroup(this);
  const QStringList names = {"&One Colour", "By &State", "By &Day", "By D&epth", "By &Flagged Beams"};
  for (int i = 0; i < names.size(); i++) {
    QAction *a = lines->addAction(names[i]);
    a->setCheckable(true);
    a->setChecked(int(hub_->map()->lineColors()) == i);
    if (i >= int(LineColors::Depth))
      a->setToolTip("From the statistics (.inf) of the files");
    line_colors->addAction(a);
    connect(a, &QAction::triggered, this, [this, i] { hub_->map()->setLineColors(LineColors(i)); });
  }
  QAction *follow = view->addAction("F&ollow Running Step");
  follow->setCheckable(true);
  follow->setChecked(settings()->value("followRun", true).toBool());
  hub_->canvas()->setFollowsRun(follow->isChecked());
  connect(follow, &QAction::toggled, this, [this](bool on) {
    hub_->canvas()->setFollowsRun(on);
    settings()->setValue("followRun", on);
  });
  QAction *top = view->addAction("Keep Window on &Top");
  top->setCheckable(true);
  top->setChecked(settings()->value("onTop", false).toBool());
  setWindowFlag(Qt::WindowStaysOnTopHint, top->isChecked());
  connect(top, &QAction::toggled, this, [this](bool on) {
    settings()->setValue("onTop", on);
    const bool shown = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, on); // Qt hides the window for this
    if (shown)
      show();
  });
  QAction *order = view->addAction("Show &Running Order");
  QAction *files = view->addAction("Show Fi&les");
  for (QAction *a : {order, files}) {
    a->setCheckable(true);
    a->setChecked(a == files || settings()->value("showOrder").toBool());
  }
  hub_->canvas()->setOrderWiresVisible(order->isChecked());
  connect(order, &QAction::toggled, this, [this](bool on) {
    hub_->canvas()->setOrderWiresVisible(on);
    settings()->setValue("showOrder", on);
  });
  connect(files, &QAction::toggled, hub_->canvas(), &Canvas::setFileWiresVisible);

  view->addSeparator();
  QAction *advanced = view->addAction("Ad&vanced Mode");
  advanced->setToolTip("Off: only what a first map needs. Scripts and results are the same in both.");
  advanced->setCheckable(true);
  connect(advanced, &QAction::toggled, hub_, [this](bool on) { hub_->setSimple(!on); });
  /* what the normal mode leaves out; a switch that is not as at first stays in view */
  auto showMode = [=] {
    const bool simple = hub_->isSimple();
    advanced->setChecked(!simple);
    for (QAction *a : {as_template, survey, image, twice, as_text, earlier, later, zones->menuAction(), zone, onward, last, arrange, fold, unfold})
      a->setVisible(!simple);
    for (const auto &[a, usual] : {std::pair(keep, true), std::pair(plots, false), std::pair(follow, true), std::pair(top, false), std::pair(order, false), std::pair(files, true)})
      a->setVisible(!simple || a->isChecked() != usual);
  };
  connect(hub_, &HubWidget::modeChanged, this, [this, showMode] {
    showMode();
    settings()->setValue("advanced", !hub_->isSimple());
    if (hub_->isSimple() && !isAtStart()) {
      files_->show();
      map_->show();
    }
  });
  QMenu *help = menuBar()->addMenu("&Help"); // macOS shows this entry in the menu of the program
  help->addAction("&About MB-System Central Hub", this, &HubWindow::about)->setMenuRole(QAction::AboutRole);
  /* a person who has used the Hub before the modes keeps the window as it was */
  if (!settings()->contains("advanced"))
    settings()->setValue("advanced", settings()->contains("panels"));
  hub_->setSimple(!settings()->value("advanced").toBool());
  showMode();

  auto *legend = new QLabel(theme::legend());
  legend->setToolTip("The kinds of work. Lines between steps have the colour of the step that writes the file.\nThe number of a step is its place in the running order. Pull from an output to an input to connect them.\nHollow pin: no step before it makes this file.");
  statusBar()->addWidget(legend);
  auto *progress = new QLabel;
  progress->setObjectName("progress");
  progress->setStyleSheet("font-weight: bold");
  progress->setContentsMargins(8, 0, 8, 0);
  progress->hide();
  statusBar()->addPermanentWidget(progress);
  auto *each_second = new QTimer(this);
  auto show_progress = [this, progress, each_second] {
    const QString text = hub_->runProgress();
    progress->setText(text);
    progress->setVisible(!text.isEmpty());
    if (text.isEmpty())
      each_second->stop();
    else if (!each_second->isActive())
      each_second->start(250); // so that no second is left out
  };
  connect(each_second, &QTimer::timeout, this, show_progress);
  connect(hub_, &HubWidget::runChanged, this, show_progress);
  connect(hub_->runner(), &Runner::nodeFinished, this, show_progress);
  auto update = [this, save_action, save_as, as_template, survey, image, now, all, from, one, zone, onward, zones, keep, unlock, stop, undo, redo, add, before, twice, as_text, earlier, later, off, remove, to_start, advanced, survey_files, survey_map, legend] {
    const bool at_start = isAtStart();
    to_start->setEnabled(!at_start);
    legend->setVisible(!at_start);
    for (QAction *a : {advanced, survey_files, survey_map})
      a->setEnabled(!at_start);
    const bool open = hub_->isOpen() && !at_start, running = hub_->isRunning();
    for (QAction *a : {save_action, save_as, as_template, image})
      a->setEnabled(open);
    zones->setEnabled(open && !running);
    for (QAction *a : {now, all, from, one, zone, onward})
      a->setEnabled(open && !running && Runner::supported());
    for (QAction *a : {add, before, twice, as_text, earlier, later, off, remove})
      a->setEnabled(open && !running);
    for (QAction *a : {survey, unlock})
      a->setEnabled(open && !running);
    keep->setEnabled(!running);
    stop->setEnabled(running);
    undo->setEnabled(!at_start && !running && hub_->undoStack()->canUndo());
    redo->setEnabled(!at_start && !running && hub_->undoStack()->canRedo());
    undo->setText(("&Undo " + hub_->undoStack()->undoText()).trimmed());
    redo->setText(("&Redo " + hub_->undoStack()->redoText()).trimmed());
    updateTitle();
  };
  connect(hub_, &HubWidget::changed, this, update);
  connect(pages_, &QStackedWidget::currentChanged, this, update);
  connect(hub_->undoStack(), &QUndoStack::indexChanged, this, update);
  connect(hub_, &HubWidget::runChanged, this, update);
  hub_->options()->setStyle(OptionStyle(qBound(0, settings()->value("optionNames", 2).toInt(), 2)));
  connect(hub_->options(), &OptionsPanel::styleChanged, this,
          [this] { settings()->setValue("optionNames", int(hub_->options()->style())); });
  update();
  restoreState(settings()->value("panels").toByteArray(), kPanels);
  connect(hub_, &HubWidget::opened, this, &HubWindow::showHub);
  connect(start_, &StartPage::backWanted, this, &HubWindow::showHub);
  connect(start_, &StartPage::offerWanted, this, &HubWindow::useOffer);
  connect(start_, &StartPage::emptyWanted, this, [this] {
    if (mayLeave())
      hub_->newScript("#!/bin/bash\n", start_->folder().path);
  });
  connect(start_, &StartPage::scriptWanted, this, [this](const QString &path) {
    if (path.isEmpty())
      askOpen();
    else if (mayLeave())
      open(path);
  }, Qt::QueuedConnection);
  showStart();
}

bool HubWindow::isAtStart() const { return pages_->currentWidget() == start_; }

/* the panels belong to a script */
void HubWindow::showStart(const QString &folder) {
  start_->setRecent(recent());
  start_->setOpenScript(!hub_->isOpen() ? QString() : hub_->path().isEmpty() ? QString("the new script") : QFileInfo(hub_->path()).fileName());
  if (!folder.isEmpty())
    start_->setFolder(folder);
  else
    start_->refresh();
  if (isAtStart())
    return;
  panels_ = saveState(kPanels);
  files_->hide();
  map_->hide();
  pages_->setCurrentWidget(start_);
}

void HubWindow::showHub() {
  if (!isAtStart())
    return;
  pages_->setCurrentWidget(hub_);
  restoreState(panels_, kPanels);
}

void HubWindow::useOffer(int index) {
  const Offer offer = start_->offers()[index];
  const QString folder = start_->folder().path;
  TemplateDialog dialog(offer, folder, this);
  if (dialog.exec() == QDialog::Accepted && mayLeave())
    hub_->newScript(dialog.script(), folder);
}

QStringList HubWindow::recent() const { return settings()->value("recentScripts").toStringList(); }

void HubWindow::addRecent(const QString &path) {
  const QString p = QFileInfo(path).absoluteFilePath();
  QStringList l = recent();
  l.removeAll(p);
  l.prepend(p);
  settings()->setValue("recentScripts", l.mid(0, 12));
}

void HubWindow::askOpen() {
  if (!mayLeave())
    return;
  const QString p = QFileDialog::getOpenFileName(this, "Open Script", QFileInfo(hub_->path()).path(), "Scripts (*.sh *.cmd *.bash *.txt);;All files (*)");
  if (!p.isEmpty())
    open(p);
}

void HubWindow::updateTitle() {
  setWindowTitle(!hub_->isOpen() ? "MB-System Central Hub"
                                 : (hub_->path().isEmpty() ? QString("New Script") : QFileInfo(hub_->path()).fileName()) + "[*] - MB-System Central Hub");
  setWindowModified(hub_->isModified());
}

void HubWindow::about() {
  QMessageBox box(QMessageBox::NoIcon, "About MB-System Central Hub", "MB-System Central Hub", QMessageBox::Ok, this);
  box.setTextFormat(Qt::RichText);
  box.setTextInteractionFlags(Qt::TextBrowserInteraction); // the link
  box.setInformativeText(QString("<p>Shows, builds and runs MB-System scripts as workflows.</p>"
                                 "<p>MB-System %1, %2</p>"
                                 "<p>Created by</p>"
                                 "<p><b>Christian dos Santos Ferreira</b><br>MARUM, University of Bremen, Germany</p>"
                                 "<p><b>David W. Caress</b><br>Monterey Bay Aquarium Research Institute, USA</p>"
                                 "<p><b>Dale N. Chayes</b><br>Center for Coastal and Ocean Mapping, University of New Hampshire, USA</p>"
                                 "<p>MB-System was created by Caress and Chayes in 1992 at the Lamont-Doherty Earth Observatory.</p>"
                                 "<p>Free software under the GNU General Public License, version 3.<br>"
                                 "<a href=\"https://github.com/dwcaress/MB-System\">github.com/dwcaress/MB-System</a></p>")
                                 .arg(MB_VERSION, MB_VERSION_DATE));
  box.exec();
}

bool HubWindow::open(const QString &path) {
  QString error;
  if (hub_->openScript(path, &error)) {
    addRecent(path);
    return true;
  }
  QMessageBox::warning(this, "Open Script", error);
  return false;
}

bool HubWindow::save(const QString &path) {
  if (path.isEmpty())
    return saveAs();
  QString error;
  if (hub_->saveScript(path, &error)) {
    addRecent(path);
    return true;
  }
  QMessageBox::warning(this, "Save", error);
  return false;
}

bool HubWindow::saveAs() {
  const QString p = QFileDialog::getSaveFileName(this, "Save As", hub_->path().isEmpty() ? hub_->folder() + "/workflow.sh" : hub_->path());
  return !p.isEmpty() && save(p);
}

void HubWindow::exportImage() {
  const QString p = QFileDialog::getSaveFileName(this, "Export Image", (hub_->path().isEmpty() ? hub_->folder() + "/workflow" : hub_->path()) + ".png", "PNG image (*.png)");
  if (!p.isEmpty() && !hub_->canvas()->image().save(p))
    QMessageBox::warning(this, "Export Image", p + ": cannot write the image");
}

bool HubWindow::mayLeave() {
  if (hub_->isRunning()) {
    if (QMessageBox::question(this, "Central Hub", "The script is still running. Stop it?",
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
      return false;
    hub_->stop();
  }
  if (!hub_->isModified())
    return true;
  const auto a = QMessageBox::question(this, "Central Hub", (hub_->path().isEmpty() ? QString("Save the new script?") : "Save the changes to " + QFileInfo(hub_->path()).fileName() + "?"),
                                       QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
  return a == QMessageBox::Discard || (a == QMessageBox::Save && save(hub_->path()));
}

void HubWindow::useForAnotherSurvey() {
  if (!mayLeave())
    return;
  SurveyDialog dialog(hub_->workflow(), hub_->catalog(), hub_->folder(), hub_->path(), this);
  if (dialog.exec() == QDialog::Accepted)
    open(dialog.script());
}

/* back from another program, which may have changed files */
void HubWindow::changeEvent(QEvent *event) {
  QMainWindow::changeEvent(event);
  if (event->type() == QEvent::ActivationChange && isActiveWindow() && hub_ && (!looked_.isValid() || looked_.elapsed() > 2000)) {
    looked_.start();
    checkProgram();
    hub_->checkFiles();
  }
}

void HubWindow::watchProgram(const QString &path) {
  program_ = path;
  program_date_ = QFileInfo(path).lastModified();
}

/* An open window goes on with the version that it was started with. */
void HubWindow::checkProgram() {
  const QFileInfo now(program_);
  if (!now.isFile() || now.lastModified() == program_date_) // not there: it is just being written
    return;
  hub_->setWarning(QString("This window is an older version: the MB-System Central Hub was updated on %1. Save your script, close the window and open the Hub again.")
                       .arg(QLocale::c().toString(now.lastModified(), "d MMMM yyyy 'at' HH:mm")));
}

void HubWindow::closeEvent(QCloseEvent *event) {
  if (mayLeave()) {
    hub_->keepView();
    settings()->setValue("panels", isAtStart() ? panels_ : saveState(kPanels));
    event->accept();
  }
  else
    event->ignore();
}

void HubWindow::dragEnterEvent(QDragEnterEvent *event) {
  if (event->mimeData()->urls().size() == 1 && event->mimeData()->urls().first().isLocalFile())
    event->acceptProposedAction();
}

void HubWindow::dropEvent(QDropEvent *event) {
  const QString path = event->mimeData()->urls().first().toLocalFile();
  if (QFileInfo(path).isDir())
    showStart(path);
  else if (mayLeave())
    open(path);
}

} // namespace hub
