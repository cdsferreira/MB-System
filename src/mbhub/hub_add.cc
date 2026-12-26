/*--------------------------------------------------------------------
 *    The MB-system:  hub_add.cc  26/12/2026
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

#include "hub_add.h"

#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include "hub_workflow.h"

namespace hub {

namespace {

/* the arrow keys choose in the list while the cursor stays in the search field */
class SearchField : public QLineEdit {
public:
  QListWidget *list = nullptr;

protected:
  void keyPressEvent(QKeyEvent *e) override {
    if (e->key() == Qt::Key_Down || e->key() == Qt::Key_Up)
      list->setCurrentRow(qBound(0, list->currentRow() + (e->key() == Qt::Key_Down ? 1 : -1), list->count() - 1));
    else
      QLineEdit::keyPressEvent(e);
  }
};

} // namespace

AddDialog::AddDialog(const Catalog &catalog, const QString &output_type, QWidget *parent)
    : QDialog(parent), catalog_(catalog), output_type_(output_type) {
  setWindowTitle(output_type.isEmpty() ? "Add Step" : "Add Step That Reads This File");
  resize(560, 480);
  auto *search = new SearchField;
  search_ = search;
  search_->setPlaceholderText(output_type.isEmpty() ? "Search by name or purpose, or type any command line" : "Search");
  search_->setClearButtonEnabled(true);
  list_ = new QListWidget;
  list_->setAccessibleName("Commands");
  list_->setAlternatingRowColors(true);
  search->list = list_;
  help_ = new QLabel;
  help_->setWordWrap(true);
  help_->setTextFormat(Qt::PlainText);
  help_->setMinimumHeight(fontMetrics().height() * 2);
  buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  buttons_->button(QDialogButtonBox::Ok)->setText("Add Step");
  auto *column = new QVBoxLayout(this);
  column->addWidget(search_);
  column->addWidget(list_, 1);
  column->addWidget(help_);
  column->addWidget(buttons_);
  connect(search_, &QLineEdit::textChanged, this, &AddDialog::fill);
  connect(list_, &QListWidget::currentItemChanged, this, &AddDialog::update);
  connect(list_, &QListWidget::itemDoubleClicked, this, &QDialog::accept);
  connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
  fill();
  search_->setFocus();
}

QString AddDialog::text() const { return search_->text().trimmed(); }

QString AddDialog::command() const {
  const QListWidgetItem *item = list_->currentItem();
  return item ? item->data(Qt::UserRole).toString() : QString();
}

void AddDialog::fill() {
  list_->clear();
  const QStringList words = text().split(' ', Qt::SkipEmptyParts);
  /* with known files first, then by whether the name fits */
  QStringList found[4];
  for (const QString &name : catalog_.names()) {
    const Command *c = catalog_.command(name);
    const bool described = !c->described.isEmpty();
    if (!output_type_.isEmpty() && !commandAccepts(*c, output_type_))
      continue;
    bool fits = true, in_name = true;
    for (const QString &w : words) {
      in_name = in_name && name.contains(w, Qt::CaseInsensitive);
      fits = fits && (name + ' ' + c->title).contains(w, Qt::CaseInsensitive);
    }
    if (fits)
      found[(in_name ? 0 : 2) + (described ? 0 : 1)] << name;
  }
  for (const QStringList &names : found)
    for (const QString &name : names) {
      auto *item = new QListWidgetItem(name + "  -  " + catalog_.command(name)->title, list_);
      item->setData(Qt::UserRole, name);
    }
  /* a whole command line, or a program that is not of MB-System */
  if (output_type_.isEmpty() && !words.isEmpty() && !catalog_.command(text()))
    new QListWidgetItem("Use as typed:  " + text(), list_);
  list_->setCurrentRow(0);
  update();
}

void AddDialog::update() {
  const QListWidgetItem *item = list_->currentItem();
  buttons_->button(QDialogButtonBox::Ok)->setEnabled(item);
  const Command *c = catalog_.command(command());
  help_->setText(!item                    ? "No command fits."
                 : !c                     ? "Added to the script exactly as typed."
                 : c->described.isEmpty() ? "Its files are not described yet: it has all options, but no connections."
                                          : "Its files can be connected.");
}

} // namespace hub
