/*--------------------------------------------------------------------
 *    The MB-system:  hub_template.cc  26/12/2026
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
#include "hub_start.h"

#include <QCommandLinkButton>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace hub {

static QLabel *heading(const QString &text) {
  auto *l = new QLabel(text);
  QFont f = l->font();
  f.setPointSizeF(f.pointSizeF() * 1.3);
  f.setBold(true);
  l->setFont(f);
  return l;
}

StartPage::StartPage(QWidget *parent) : QWidget(parent) {
  pool_.setMaxThreadCount(1);
  back_ = new QPushButton;
  back_->hide();
  auto *choose = new QPushButton("Choose Data Folder...");
  choose->setToolTip("The folder with the sonar files, or with their datalist.\nIt can also be dropped on the window.");
  path_ = new QLabel;
  path_->setTextFormat(Qt::PlainText);
  path_->setWordWrap(true);
  path_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  found_ = new QLabel("The Hub looks at what is in the folder and offers workflows that fit.");
  found_->setTextFormat(Qt::PlainText);
  found_->setWordWrap(true);
  hint_ = new QLabel;
  hint_->setTextFormat(Qt::PlainText);
  hint_->setWordWrap(true);
  hint_->hide();
  recent_ = new QListWidget;
  recent_->setAccessibleName("Recent scripts");
  recent_->setTextElideMode(Qt::ElideMiddle);
  recent_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  no_recent_ = new QLabel("The scripts that you open or save are listed here.");
  no_recent_->setWordWrap(true);
  auto *open = new QPushButton("Open Script...");
  auto *empty = new QPushButton("Empty Script");

  auto *page = new QWidget;
  column_ = new QVBoxLayout(page);
  column_->setContentsMargins(0, 0, 16, 0);
  column_->setSpacing(10);
  column_->addWidget(heading("Start with your data"));
  auto *row = new QHBoxLayout;
  row->addWidget(choose);
  row->addWidget(path_, 1);
  column_->addLayout(row);
  column_->addWidget(found_);
  column_->addWidget(hint_);
  column_->addStretch(1);
  auto *scroll = new QScrollArea;
  scroll->setWidget(page);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);

  auto *right = new QVBoxLayout;
  right->setSpacing(10);
  right->addWidget(heading("Go on with a script"));
  right->addWidget(no_recent_);
  right->addWidget(recent_, 1);
  auto *buttons = new QHBoxLayout;
  buttons->addWidget(open);
  buttons->addWidget(empty);
  buttons->addStretch(1);
  right->addLayout(buttons);
  right->addStretch(0); // takes the room if the list is hidden
  auto *both = new QHBoxLayout;
  both->setSpacing(32);
  both->addWidget(scroll, 3);
  both->addLayout(right, 2);
  auto *all = new QVBoxLayout(this);
  all->setContentsMargins(40, 28, 40, 28);
  all->setSpacing(20);
  all->addWidget(back_, 0, Qt::AlignLeft);
  all->addLayout(both, 1);

  connect(back_, &QPushButton::clicked, this, &StartPage::backWanted);
  connect(open, &QPushButton::clicked, this, [this] { emit scriptWanted(QString()); });
  connect(empty, &QPushButton::clicked, this, &StartPage::emptyWanted);
  connect(choose, &QPushButton::clicked, this, [this] {
    const QString f = QFileDialog::getExistingDirectory(this, "Data Folder", folder_.path.isEmpty() ? firstFolder() : folder_.path);
    if (!f.isEmpty())
      setFolder(f);
  });
  /* a click, or the Return key */
  auto start = [this](QListWidgetItem *i) { emit scriptWanted(i->data(Qt::UserRole).toString()); };
  connect(recent_, &QListWidget::itemClicked, this, start);
  connect(recent_, &QListWidget::itemActivated, this, [start, this](QListWidgetItem *i) {
    if (isVisible())
      start(i);
  });
}

/* the folder that the program was started in; started from the desktop it has none of its own */
QString StartPage::firstFolder() {
  const QString here = QDir::currentPath();
  return QDir(here).isRoot() || here.startsWith(QCoreApplication::applicationDirPath()) ? QDir::homePath() : here;
}

StartPage::~StartPage() {
  cancel_ = true;
  pool_.waitForDone();
}

void StartPage::setOpenScript(const QString &name) {
  back_->setText("Back to " + name);
  back_->setVisible(!name.isEmpty());
}

void StartPage::setRecent(const QStringList &scripts) {
  recent_->clear();
  for (const QString &s : scripts) {
    const QFileInfo f(s);
    if (!f.isFile())
      continue;
    auto *i = new QListWidgetItem(f.fileName() + '\n' + QDir::toNativeSeparators(f.path()), recent_);
    i->setData(Qt::UserRole, s);
    i->setToolTip(QDir::toNativeSeparators(s));
  }
  recent_->setVisible(recent_->count() > 0);
  no_recent_->setVisible(recent_->count() == 0);
}

void StartPage::refresh() {
  if (!folder_.path.isEmpty())
    setFolder(folder_.path);
}

void StartPage::setFolder(const QString &folder) {
  const QString path = QDir::cleanPath(QDir(folder).absolutePath());
  path_->setText(QDir::toNativeSeparators(path));
  if (path != folder_.path || !results_) {
    delete results_;
    results_ = nullptr;
    offers_.clear();
    found_->setText("Looking at the files...");
    hint_->hide();
  }
  folder_.path = path;
  looking_ = true;
  const int turn = ++turn_;
  pool_.start([this, path, turn] { // the destructor waits for it
    const DataFolder d = lookAtFolder(path, &cancel_);
    if (!cancel_)
      QMetaObject::invokeMethod(this, [this, d, turn] {
        if (turn != turn_)
          return;
        looking_ = false;
        show(d);
        emit looked();
      }, Qt::QueuedConnection);
  });
}

void StartPage::show(const DataFolder &folder) {
  folder_ = folder;
  offers_ = findOffers(folder, loadTemplates());
  const bool files = !folder.raw.isEmpty() || !folder.datalist.isEmpty() || folder.preprocessed.count > 0;
  found_->setText((files ? "Found: " : "") + describe(folder).join(", ") + (files ? "." : ""));
  delete results_;
  results_ = new QWidget;
  auto *list = new QVBoxLayout(results_);
  list->setContentsMargins(0, 0, 0, 0);
  list->setSpacing(4);
  for (int i = 0; i < offers_.size(); i++) {
    const Offer &o = offers_[i];
    auto *b = new QCommandLinkButton(o.form.title, "For " + o.about + ". " + o.form.about);
    b->setObjectName(o.form.name);
    connect(b, &QPushButton::clicked, this, [this, i] { emit offerWanted(i); });
    list->addWidget(b);
  }
  if (files && !folder.below.isEmpty()) {
    list->addSpacing(8);
    list->addWidget(new QLabel("Or only the files of a folder inside:"));
  }
  for (const FileKind &k : folder.below) {
    auto *b = new QPushButton(k.suffix + (k.count == 1 ? QString(": %2").arg(k.first) : QString(": %1 files, such as %2").arg(k.count).arg(k.first)));
    b->setObjectName("below");
    const QString inside = folder.path + '/' + k.suffix;
    connect(b, &QPushButton::clicked, this, [this, inside] { setFolder(inside); }, Qt::QueuedConnection);
    list->addWidget(b, 0, Qt::AlignLeft);
  }
  column_->insertWidget(column_->count() - 1, results_);
  hint_->setText(!offers_.isEmpty() ? "What do you want to make?"
                 : files            ? "There is no ready-made workflow for these files yet. Start with an empty script and add the steps."
                                    : QString());
  hint_->setVisible(!hint_->text().isEmpty());
}

} // namespace hub
