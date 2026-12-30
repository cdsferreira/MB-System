/*--------------------------------------------------------------------
 *    The MB-system:  hub_tree.cc  27/12/2026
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
#include "hub_tree.h"

#include <algorithm>
#include <functional>

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace hub {

namespace {

enum Column { kName, kState, kNote, kFlagged, kStart };
constexpr int kPath = Qt::UserRole, kKind = Qt::UserRole + 1;

/* readable on a light and on a dark background */
QColor colorOf(FileState state, bool dark) {
  switch (state) {
  case FileState::Missing: return dark ? QColor(255, 120, 120) : QColor(198, 40, 40);
  case FileState::Outdated:
  case FileState::Edited: return dark ? QColor(255, 180, 60) : QColor(170, 85, 0);
  case FileState::Processed: return dark ? QColor(130, 220, 140) : QColor(27, 115, 40);
  default: return {};
  }
}

/* a sign besides the colour */
QString signOf(FileState state) {
  switch (state) {
  case FileState::Missing: return QString::fromUtf8("\u2717 ");
  case FileState::Outdated:
  case FileState::Edited: return QString::fromUtf8("\u25CF ");
  case FileState::Processed: return QString::fromUtf8("\u2713 ");
  default: return QString::fromUtf8("\u25CB ");
  }
}

bool isFile(const QTreeWidgetItem *item) { return item->data(kName, kKind).toInt() == int(SurveyItem::Kind::File); }

} // namespace

SurveyPanel::SurveyPanel(QWidget *parent) : QWidget(parent) {
  lists_ = new QComboBox;
  lists_->setAccessibleName("Datalist");
  lists_->setToolTip("The datalist of the survey. It may name other datalists, one for each area or leg.");
  lists_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  auto *again = new QToolButton;
  again->setText(QString::fromUtf8("\u21BB"));
  again->setToolTip("Look at the files again");
  again->setAccessibleName("Refresh");
  find_ = new QLineEdit;
  find_->setPlaceholderText("Find files: name, state or note");
  find_->setClearButtonEnabled(true);
  find_->setAccessibleName("Find files");
  tree_ = new QTreeWidget;
  tree_->setAccessibleName("Files of the survey");
  tree_->setHeaderLabels({"File", "State", "Note", "Flagged", "Start (UTC)"});
  tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  tree_->setUniformRowHeights(true);
  tree_->setTextElideMode(Qt::ElideMiddle); // the names of a survey often begin alike
  tree_->setContextMenuPolicy(Qt::CustomContextMenu);
  tree_->header()->setStretchLastSection(false);
  tree_->setColumnWidth(kName, 230);
  tree_->setColumnWidth(kState, 125);
  tree_->setColumnWidth(kNote, 110);
  tree_->setColumnWidth(kFlagged, 65);
  tree_->setColumnWidth(kStart, 125);
  tree_->headerItem()->setToolTip(kNote, "Your notes. Double-click to write one. They are kept in a text file beside the datalist.");
  tree_->headerItem()->setToolTip(kFlagged, "Flagged beams, from the statistics (.inf) of the processed file, else of the file itself");
  count_ = new QLabel;
  count_->setWordWrap(true);
  on_ = new QPushButton("All On");
  off_button_ = new QPushButton("All Off");
  zoom_ = new QPushButton("Zoom To");
  zoom_->setToolTip("Shows the selected files, folders or datalists on the map");
  zoom_->setEnabled(false);
  save_ = new QPushButton("Save Datalist...");
  save_->setToolTip("Writes a datalist of the files that are on, and a second one, with a p at the end of its name,\nthat stands for their processed files: use this one to grid only these files");
  auto *top = new QHBoxLayout;
  top->addWidget(lists_, 1);
  top->addWidget(again);
  auto *buttons = new QHBoxLayout;
  buttons->addWidget(on_);
  buttons->addWidget(off_button_);
  buttons->addWidget(zoom_);
  buttons->addWidget(save_);
  buttons->addStretch();
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->addLayout(top);
  layout->addWidget(find_);
  layout->addWidget(tree_, 1);
  layout->addWidget(count_);
  layout->addLayout(buttons);

  pool_.setMaxThreadCount(1);
  timer_.setInterval(5000);
  connect(&timer_, &QTimer::timeout, this, &SurveyPanel::refresh);
  connect(again, &QToolButton::clicked, this, [this] {
    listDatalists();
    refresh();
  });
  connect(lists_, &QComboBox::activated, this, &SurveyPanel::chooseDatalist);
  connect(find_, &QLineEdit::textChanged, this, &SurveyPanel::filter);
  connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
    if (!filling_ && column == kName)
      checked(item);
  });
  connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
    zoom_->setEnabled(!tree_->selectedItems().isEmpty());
    if (!filling_)
      emit filesSelected(selectedFiles());
  });
  connect(zoom_, &QPushButton::clicked, this, [this] { emit zoomWanted(selectedFiles()); });
  connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int column) {
    if (isFile(item) && column == kNote)
      askNote({item->data(kName, kPath).toString()});
    else if (isFile(item)) // the others open and close
      emit zoomWanted({item->data(kName, kPath).toString()});
  });
  connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint &at) { showMenuFor(tree_->viewport()->mapToGlobal(at)); });
  auto all = [this](bool on) {
    QStringList files;
    for (QTreeWidgetItemIterator i(tree_); *i; ++i)
      if (isFile(*i))
        files << (*i)->data(kName, kPath).toString();
    switchFiles(files, on);
  };
  connect(on_, &QPushButton::clicked, this, [all] { all(true); });
  connect(off_button_, &QPushButton::clicked, this, [all] { all(false); });
  connect(save_, &QPushButton::clicked, this, &SurveyPanel::askSave);
  updateCounts();
}

SurveyPanel::~SurveyPanel() {
  cancel_ = true;
  pool_.waitForDone();
}

QString SurveyPanel::inFolder(const QString &path) const {
  const QString r = QDir(folder_).relativeFilePath(path);
  return r.startsWith("../") ? path : r;
}

void SurveyPanel::setFolder(const QString &folder) {
  if (folder == folder_)
    return;
  folder_ = folder;
  off_.clear();
  datalist_.clear();
  listDatalists();
  setDatalist(folder == QDir::homePath() ? QString() : findDatalists(folder).value(0));
  by_itself_ = true;
}

/* those of the folder, the chosen one, and a way to others */
void SurveyPanel::listDatalists() {
  lists_->clear();
  if (!folder_.isEmpty() && folder_ != QDir::homePath())
    for (const QString &name : findDatalists(folder_))
      lists_->addItem(name, folder_ + '/' + name);
  if (!datalist_.isEmpty() && lists_->findData(datalist_) < 0)
    lists_->insertItem(0, inFolder(datalist_), datalist_);
  lists_->addItem("Other datalist...");
  lists_->setCurrentIndex(datalist_.isEmpty() ? -1 : lists_->findData(datalist_));
}

bool SurveyPanel::setDatalist(const QString &path) {
  const QString full = path.isEmpty() ? QString() : QDir::cleanPath(QDir(folder_).absoluteFilePath(path));
  if (!full.isEmpty() && !QFileInfo(full).isFile())
    return false;
  datalist_ = full;
  by_itself_ = false;
  listDatalists();
  number_++;
  showSurvey(SurveyItem());
  refresh();
  return true;
}

void SurveyPanel::chooseDatalist(int index) {
  QString path = lists_->itemData(index).toString();
  if (path.isEmpty())
    path = QFileDialog::getOpenFileName(this, "Datalist of the Survey", folder_, "Datalists (*.mb-1);;All files (*)");
  if (path.isEmpty() || path == datalist_)
    listDatalists(); // as it was
  else if (setDatalist(path))
    emit switched();
}

void SurveyPanel::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  if (old_)
    refresh();
}

void SurveyPanel::setRunning(bool on) {
  if (on)
    timer_.start();
  else
    timer_.stop();
}

void SurveyPanel::refresh() {
  if (!isVisible() && !(other_ && other_->isVisible())) {
    old_ = true;
    return;
  }
  if (busy_) {
    again_ = true;
    return;
  }
  old_ = again_ = false;
  /* a run may have made one, or first that of the raw files and then that of the preprocessed ones */
  if ((datalist_.isEmpty() || (by_itself_ && off_.isEmpty())) && folder_ != QDir::homePath() && !folder_.isEmpty())
    if (const QString made = findDatalists(folder_).value(0); !made.isEmpty() && folder_ + '/' + made != datalist_) {
      by_itself_ = true;
      datalist_ = folder_ + '/' + made;
      number_++;
      listDatalists();
    }
  if (datalist_.isEmpty()) {
    showSurvey(SurveyItem());
    emit surveyRead();
    return;
  }
  busy_ = true;
  updateCounts();
  const QString path = datalist_;
  const int number = number_;
  pool_.start([this, path, number] {
    const SurveyItem survey = readSurvey(path, &cancel_);
    if (!cancel_) // else the panel goes, and waits for this
      QMetaObject::invokeMethod(this, [this, survey, number] {
        busy_ = false;
        if (number == number_)
          showSurvey(survey);
        else
          again_ = true;
        if (again_)
          refresh();
        else
          emit surveyRead();
      }, Qt::QueuedConnection);
  });
}

/* The same tree gets new states, so that it keeps what is open, selected and in view. */
static bool sameTree(const QTreeWidgetItem *item, const SurveyItem &survey) {
  if (item->childCount() != survey.items.size())
    return false;
  for (int i = 0; i < item->childCount(); i++)
    if (item->child(i)->data(kName, kPath).toString() != survey.items[i].path || item->child(i)->data(kName, kKind).toInt() != int(survey.items[i].kind) ||
        !sameTree(item->child(i), survey.items[i]))
      return false;
  return true;
}

void SurveyPanel::showSurvey(const SurveyItem &survey) {
  survey_ = survey;
  filling_ = true;
  SurveyItem top; // holds the datalist of the survey as the one top item
  if (!survey.path.isEmpty())
    top.items << survey;
  if (!sameTree(tree_->invisibleRootItem(), top)) {
    QSet<QString> closed, known;
    const QStringList selected = selectedFiles();
    for (QTreeWidgetItemIterator i(tree_, QTreeWidgetItemIterator::HasChildren); *i; ++i) {
      known << (*i)->data(kName, kPath).toString();
      if (!(*i)->isExpanded())
        closed << (*i)->data(kName, kPath).toString();
    }
    tree_->clear();
    std::function<void(QTreeWidgetItem *, const SurveyItem &)> build = [&](QTreeWidgetItem *parent, const SurveyItem &from) {
      for (const SurveyItem &s : from.items) {
        auto *item = new QTreeWidgetItem(parent);
        item->setData(kName, kPath, s.path);
        item->setData(kName, kKind, int(s.kind));
        build(item, s);
        /* a large survey opens with its parts closed */
        if (!s.items.isEmpty())
          item->setExpanded(known.contains(s.path) ? !closed.contains(s.path) : s.items.size() <= 60 || &from == &top);
      }
    };
    build(tree_->invisibleRootItem(), top);
    if (!selected.isEmpty())
      selectFiles(selected);
    filling_ = true;
  }
  fill(tree_->invisibleRootItem(), top);
  filling_ = false;
  filter();
  updateCounts();
}

void SurveyPanel::fill(QTreeWidgetItem *parent, const SurveyItem &survey) {
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  for (int i = 0; i < survey.items.size(); i++) {
    const SurveyItem &s = survey.items[i];
    QTreeWidgetItem *item = parent->child(i);
    item->setText(kName, s.name);
    if (s.kind == SurveyItem::Kind::File) {
      item->setText(kState, signOf(s.state) + stateName(s.state) + (s.locked ? ", locked" : ""));
      item->setForeground(kState, colorOf(s.state, dark).isValid() ? QBrush(colorOf(s.state, dark)) : QBrush());
      item->setText(kNote, s.note);
      item->setToolTip(kNote, s.note);
      item->setText(kFlagged, s.flagged < 0 ? QString() : QString::number(s.flagged, 'f', 1) + " %");
      item->setTextAlignment(kFlagged, Qt::AlignRight | Qt::AlignVCenter);
      item->setText(kStart, s.start.toString("yyyy-MM-dd HH:mm"));
      item->setCheckState(kName, off_.contains(s.path) ? Qt::Unchecked : Qt::Checked);
      const QString tip = s.path + "\n" + s.why + (s.locked ? "\nLocked: a program works on it, or left its lock. mbprocess leaves it out." : "");
      item->setToolTip(kName, tip);
      item->setToolTip(kState, tip);
      continue;
    }
    fill(item, s);
    const SurveyCount c = countFiles(s, off_);
    const int done = c.states[int(FileState::Processed)];
    const FileState worst = c.states[int(FileState::Missing)] ? FileState::Missing : c.states[int(FileState::Outdated)] ? FileState::Outdated
                            : done == c.files ? FileState::Processed : FileState::Unprocessed;
    QFont f = font();
    f.setBold(true);
    item->setFont(kName, f);
    item->setToolTip(kName, s.path + (s.why.isEmpty() ? "" : "\n" + s.why));
    if (c.files == 0) {
      item->setText(kState, s.state == FileState::Missing ? signOf(FileState::Missing) + (s.why.contains("itself") ? "names itself" : "missing") : "no files");
      item->setForeground(kState, s.state == FileState::Missing ? QBrush(colorOf(FileState::Missing, dark)) : QBrush());
      item->setData(kName, Qt::CheckStateRole, QVariant()); // nothing to switch
      continue;
    }
    item->setText(kState, signOf(worst) + QString("%1 of %2 done").arg(done).arg(c.files));
    item->setForeground(kState, colorOf(worst, dark).isValid() ? QBrush(colorOf(worst, dark)) : QBrush());
    QStringList states;
    for (int k = 0; k < 7; k++)
      if (c.states[k])
        states << QString("%1 %2").arg(c.states[k]).arg(stateName(FileState(k)));
    if (c.locked)
      states << QString("%1 locked").arg(c.locked);
    item->setToolTip(kState, states.join('\n'));
    item->setCheckState(kName, c.on == c.files ? Qt::Checked : c.on ? Qt::PartiallyChecked : Qt::Unchecked);
  }
}

static void filesIn(const QTreeWidgetItem *item, QStringList *files) {
  if (isFile(item))
    *files << item->data(kName, kPath).toString();
  for (int i = 0; i < item->childCount(); i++)
    filesIn(item->child(i), files);
}

/* a click on a switch: of a folder or datalist for all in it, of a selected row for all selected ones */
void SurveyPanel::checked(QTreeWidgetItem *item) {
  QStringList files;
  if (item->isSelected())
    files = selectedFiles();
  else
    filesIn(item, &files);
  switchFiles(files, item->checkState(kName) != Qt::Unchecked);
}

void SurveyPanel::switchFiles(const QStringList &files, bool on) {
  const QSet<QString> before = off_;
  for (const QString &f : files)
    if (on)
      off_.remove(f);
    else
      off_ << f;
  filling_ = true;
  if (tree_->topLevelItemCount()) {
    SurveyItem top;
    top.items << survey_;
    fill(tree_->invisibleRootItem(), top);
  }
  filling_ = false;
  updateCounts();
  if (off_ != before)
    emit switched();
}

QStringList SurveyPanel::filesOn() const {
  QStringList all, on;
  filesIn(tree_->invisibleRootItem(), &all);
  for (const QString &f : all)
    if (!off_.contains(f) && !on.contains(f))
      on << f;
  return on;
}

void SurveyPanel::updateCounts() {
  const SurveyCount c = countFiles(survey_, off_);
  QStringList t;
  if (datalist_.isEmpty())
    t << "No datalist in the working folder yet. A script that makes one, or \"Other datalist\" above, fills this list";
  else if (busy_ && c.files == 0)
    t << "Looking at the files...";
  else {
    t << QString("%1 of %2 files are on").arg(c.on).arg(c.files);
    for (FileState s : {FileState::Processed, FileState::Outdated, FileState::Edited, FileState::Missing})
      if (c.states[int(s)])
        t << QString("%1 %2").arg(c.states[int(s)]).arg(stateName(s));
    if (c.locked)
      t << QString("%1 locked").arg(c.locked);
  }
  count_->setText(t.join(", ") + (c.on < c.files ? ".\nThe list beside Run tells whether it uses only these or all files. Save Datalist writes a list of them." : c.files ? "." : ""));
  on_->setEnabled(c.on < c.files);
  off_button_->setEnabled(c.on > 0);
  save_->setEnabled(c.on > 0);
}

void SurveyPanel::filter() {
  const QString wanted = find_->text().trimmed();
  std::function<bool(QTreeWidgetItem *, bool)> look = [&](QTreeWidgetItem *item, bool all) {
    all = all || item->text(kName).contains(wanted, Qt::CaseInsensitive) || (isFile(item) && (item->text(kState) + '\n' + item->text(kNote)).contains(wanted, Qt::CaseInsensitive));
    bool any = all;
    for (int i = 0; i < item->childCount(); i++)
      any = look(item->child(i), all) || any;
    item->setHidden(!any);
    if (any && !wanted.isEmpty() && item->childCount())
      item->setExpanded(true);
    return any;
  };
  if (const QTreeWidgetItem *top = tree_->topLevelItem(0)) // which stays in view
    for (int i = 0; i < top->childCount(); i++)
      look(top->child(i), wanted.isEmpty());
}

QStringList SurveyPanel::selectedFiles() const {
  QStringList files;
  for (const QTreeWidgetItem *i : tree_->selectedItems())
    if (!i->isHidden())
      filesIn(i, &files);
  files.removeDuplicates();
  return files;
}

void SurveyPanel::selectFiles(const QStringList &files) {
  const QSet<QString> wanted(files.begin(), files.end());
  const bool before = filling_;
  filling_ = true; // no answer to who asked for it
  QTreeWidgetItem *first = nullptr;
  tree_->clearSelection();
  for (QTreeWidgetItemIterator i(tree_); *i; ++i)
    if (isFile(*i) && wanted.contains((*i)->data(kName, kPath).toString())) {
      (*i)->setSelected(true);
      first = first ? first : *i;
    }
  if (first)
    tree_->scrollToItem(first);
  filling_ = before;
}

void SurveyPanel::showMenuFor(const QPoint &global) {
  const QStringList files = selectedFiles();
  if (files.isEmpty())
    return;
  const QString what = files.size() == 1 ? QString("File") : QString("%1 Files").arg(files.size());
  QMenu menu;
  menu.addAction("Zoom To", this, [this, files] { emit zoomWanted(files); });
  menu.setToolTipsVisible(true);
  menu.addSeparator();
  const QPair<const char *, const char *> editors[] = {{"mbeditviz-qt", "Soundings of all selected files together, in 3D"},
                                                       {"mbedit-qt", "Soundings ping by ping, one file after the other"},
                                                       {"mbnavedit-qt", "Navigation, one file after the other"},
                                                       {"mbvelocitytool-qt", "Sound speed profile, with the first of the selected files"}};
  for (const auto &e : editors) {
    const QString program = e.first;
    menu.addAction("Edit in " + program, this, [this, files, program] { emit editWanted(files, program); })->setToolTip(e.second);
  }
  menu.addSeparator();
  menu.addAction(files.size() == 1 ? QString("Note...") : QString("Note on %1 Files...").arg(files.size()), this, [this, files] { askNote(files); });
  menu.addSeparator();
  menu.addAction("Switch " + what + " On", this, [this, files] { switchFiles(files, true); });
  menu.addAction("Switch " + what + " Off", this, [this, files] { switchFiles(files, false); });
  menu.addAction(files.size() == 1 ? "Only This File On" : "Only These On", this, [this, files] {
    QStringList all;
    filesIn(tree_->invisibleRootItem(), &all);
    const QSet<QString> keep(files.begin(), files.end());
    all.removeIf([&keep](const QString &f) { return keep.contains(f); });
    off_.subtract(keep);
    switchFiles(all, false);
    if (all.isEmpty())
      emit switched();
  });
  menu.exec(global);
}

bool SurveyPanel::setNote(const QStringList &files, const QString &note, QString *error) {
  if (!writeNote(datalist_, files, note, error))
    return false;
  if (busy_)
    again_ = true; // what is on its way may have the notes of before
  SurveyItem now = survey_;
  fillNotes(&now, readNotes(datalist_));
  showSurvey(now);
  emit surveyRead();
  return true;
}

void SurveyPanel::askNote(const QStringList &files) {
  const QHash<QString, QString> notes = readNotes(datalist_);
  QString before = notes.value(files.value(0));
  for (const QString &f : files)
    if (notes.value(f) != before)
      before.clear(); // they have several
  bool ok = false;
  const QString note = QInputDialog::getText(this, "Note", files.size() == 1 ? "Note on " + QFileInfo(files.first()).fileName() + ":" : QString("One note for all %1 selected files:").arg(files.size()),
                                             QLineEdit::Normal, before, &ok);
  QString error;
  if (ok && !setNote(files, note, &error))
    QMessageBox::warning(this, "Note", "The note was not written. " + error);
}

QString SurveyPanel::processedList(const QString &path) {
  return path.endsWith(".mb-1") ? path.chopped(5) + "p.mb-1" : path + "p.mb-1";
}

bool SurveyPanel::saveDatalist(const QString &path, QString *error) const {
  auto write = [error](const QString &file, const QByteArray &text) {
    QSaveFile f(file);
    if (f.open(QIODevice::WriteOnly) && f.write(text) == text.size() && f.commit())
      return true;
    *error = file + ": " + f.errorString();
    return false;
  };
  if (!write(path, datalistText(survey_, off_, QFileInfo(path).absolutePath()).toUtf8()))
    return false;
  /* and one for the processed files, as mbdatalist makes it */
  const QByteArray text = "$PROCESSED\n" + QFileInfo(path).fileName().toUtf8() + " -1\n";
  const QString second = processedList(path);
  QFile there(second);
  if (there.exists() && (!there.open(QIODevice::ReadOnly) || there.readAll() != text)) {
    *error = path + " is written, but not " + second + ", which would use the processed files: another file has this name.";
    return false;
  }
  there.close(); // Windows does not replace a file that is open
  return write(second, text);
}

void SurveyPanel::askSave() {
  /* a name that no grid gets: mbgrid -O NAME writes over NAME.mb-1 */
  const QString path = QFileDialog::getSaveFileName(this, "Save Datalist of the Files That Are On", folder_ + "/datalist_selection.mb-1", "Datalists (*.mb-1)");
  if (path.isEmpty())
    return;
  /* a list that the survey is made of would lose the files that are off */
  std::function<bool(const SurveyItem &)> in_use = [&](const SurveyItem &i) {
    return (i.kind == SurveyItem::Kind::List && QFileInfo(i.path) == QFileInfo(path)) || std::any_of(i.items.begin(), i.items.end(), in_use);
  };
  QString error = "This datalist belongs to the survey. Choose another name.";
  if ((QFileInfo::exists(path) && in_use(survey_)) || !saveDatalist(path, &error))
    QMessageBox::warning(this, "Save Datalist", error);
  else
    listDatalists();
}

QJsonObject SurveyPanel::state() const {
  QJsonObject o;
  QStringList off;
  for (const QString &f : off_)
    off << inFolder(f);
  off.sort();
  if (!datalist_.isEmpty() && (!off.isEmpty() || inFolder(datalist_) != findDatalists(folder_).value(0)))
    o["datalist"] = inFolder(datalist_);
  if (!off.isEmpty())
    o["off"] = QJsonArray::fromStringList(off);
  return o;
}

void SurveyPanel::restore(const QJsonObject &state) {
  off_.clear();
  for (const QJsonValue &v : state["off"].toArray())
    off_ << QDir::cleanPath(QDir(folder_).absoluteFilePath(v.toString()));
  const QString list = state["datalist"].toString();
  if (list.isEmpty() || !setDatalist(list))
  {
    setDatalist(folder_ == QDir::homePath() ? QString() : findDatalists(folder_).value(0));
    by_itself_ = true;
  }
}

} // namespace hub
