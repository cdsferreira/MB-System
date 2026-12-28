/*--------------------------------------------------------------------
 *    The MB-system:  hub_template_dialog.cc  26/12/2026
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

#include "hub_template_dialog.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>

namespace hub {

TemplateEditor::TemplateEditor(const Template &start, QWidget *parent) : QDialog(parent), original_(start.name) {
  setWindowTitle(original_.isEmpty() ? QString("New Template") : "Edit Template " + original_);
  resize(860, 640);
  name_ = new QLineEdit(original_);
  name_->setAccessibleName("File name");
  name_->setPlaceholderText("my_template");
  text_ = new QPlainTextEdit(start.source);
  text_->setAccessibleName("Template");
  text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  text_->setLineWrapMode(QPlainTextEdit::NoWrap);
  auto *help = new QLabel("<b>#: title:</b> name in the list &nbsp; <b>#: about:</b> what it does &nbsp; <b>#: fits: .all</b> &nbsp; for the start page<br>"
                          "<b>#: ask: SIZE | Cell size in meters | 50 | number</b> &nbsp; asks for a value; it replaces @SIZE@ in the script.<br>"
                          "SIZE? may stay empty; [[ --spacing=@SIZE@/@SIZE@/meters]] is then left out. The last part, number or suffix, is a check and may be missing.<br>"
                          "@LIST:processed@: the datalist of the processed files. @SUFFIX:preprocessed@: the ending that mbpreprocess gives.");
  help->setTextFormat(Qt::RichText);
  help->setWordWrap(true);
  help->setTextInteractionFlags(Qt::TextSelectableByMouse);
  problem_ = new QLabel;
  problem_->setWordWrap(true);
  problem_->setAccessibleName("Problem");
  problem_->setStyleSheet("color: #b00020");
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
  auto *row = new QFormLayout;
  row->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  row->addRow("File name:", name_);
  auto *where = new QLabel("Saved in " + QDir::toNativeSeparators(ownTemplateFolder()));
  where->setWordWrap(true);
  row->addRow("", where);
  auto *column = new QVBoxLayout(this);
  column->addLayout(row);
  column->addWidget(text_, 1);
  column->addWidget(help);
  column->addWidget(problem_);
  column->addWidget(buttons);
  connect(text_, &QPlainTextEdit::textChanged, this, &TemplateEditor::check);
  connect(buttons, &QDialogButtonBox::accepted, this, &TemplateEditor::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &TemplateEditor::reject);
  check();
}

void TemplateEditor::check() {
  const QString p = readTemplate(name_->text(), text_->toPlainText()).problem();
  problem_->setText(p.isEmpty() ? QString() : "Mistake: " + p + ".");
}

void TemplateEditor::accept() {
  const QString name = name_->text().trimmed();
  check();
  if (!problem_->text().isEmpty())
    return;
  if (name != original_)
    for (const Template &t : loadTemplates())
      if (QString::compare(t.name, name, Qt::CaseInsensitive) == 0) {
        problem_->setText("There is a template " + t.name + " already. Choose another file name.");
        return;
      }
  QString text = text_->toPlainText(), error;
  if (!text.endsWith('\n'))
    text += '\n';
  if (!saveTemplate(name, text, name == original_, &error)) {
    problem_->setText(error);
    return;
  }
  saved_ = name;
  QDialog::accept();
}

void TemplateEditor::reject() {
  if (text_->document()->isModified() &&
      QMessageBox::question(this, "Template", "Discard the changes to this template?", QMessageBox::Discard | QMessageBox::Cancel,
                            QMessageBox::Cancel) != QMessageBox::Discard)
    return;
  QDialog::reject();
}

/*--------------------------------------------------------------------*/

TemplateDialog::TemplateDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle("New Script from Template");
  resize(820, 460);
  list_ = new QListWidget;
  list_->setAccessibleName("Templates");
  about_ = new QLabel;
  about_->setWordWrap(true);
  problem_ = new QLabel;
  problem_->setWordWrap(true);
  problem_->setAccessibleName("Problem");
  problem_->setStyleSheet("color: #b00020");
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  create_ = buttons->button(QDialogButtonBox::Ok);
  create_->setText("Create Script");
  auto *add = new QPushButton("New...");
  edit_ = new QPushButton("Edit...");
  remove_ = new QPushButton("Delete...");
  auto *folder = new QPushButton("Open Folder");
  folder->setToolTip("Own templates: " + QDir::toNativeSeparators(ownTemplateFolder()));
  auto *own = new QHBoxLayout;
  for (QPushButton *b : {add, edit_, remove_, folder}) {
    b->setAutoDefault(false);
    own->addWidget(b);
  }
  auto *page = new QWidget;
  scroll_ = new QScrollArea;
  scroll_->setWidget(page);
  scroll_->setWidgetResizable(true);
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  right_ = new QVBoxLayout(page);
  right_->setContentsMargins(4, 0, 8, 0);
  right_->addWidget(about_);
  over_ = new QLabel;
  over_->setWordWrap(true);
  over_->setTextFormat(Qt::PlainText);
  over_->setAccessibleName("Files written over");
  over_->hide();
  right_->addWidget(over_);
  right_->addStretch(1);
  auto *beside = new QVBoxLayout;
  beside->addWidget(scroll_, 1);
  beside->addWidget(problem_); // always in view
  auto *row = new QHBoxLayout;
  choice_ = new QWidget;
  auto *left = new QVBoxLayout(choice_);
  left->setContentsMargins(0, 0, 0, 0);
  left->addWidget(list_, 1);
  left->addLayout(own);
  row->addWidget(choice_);
  row->addLayout(beside, 1);
  auto *column = new QVBoxLayout(this);
  column->addLayout(row, 1);
  column->addWidget(buttons);
  connect(list_, &QListWidget::currentRowChanged, this, &TemplateDialog::showTemplate);
  connect(buttons, &QDialogButtonBox::accepted, this, &TemplateDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(add, &QPushButton::clicked, this, [this] { edit(newTemplate(QString())); });
  connect(edit_, &QPushButton::clicked, this, [this] { edit(templates_[list_->currentRow()]); });
  connect(remove_, &QPushButton::clicked, this, &TemplateDialog::removeOwn);
  connect(folder, &QPushButton::clicked, this, [this] {
    if (!QDir().mkpath(ownTemplateFolder()) || !QDesktopServices::openUrl(QUrl::fromLocalFile(ownTemplateFolder())))
      problem_->setText(ownTemplateFolder() + ": cannot open this folder.");
  });
  reload(QString());
}

TemplateDialog::TemplateDialog(const Offer &offer, const QString &folder, QWidget *parent) : TemplateDialog(parent) {
  offer_ = offer;
  folder_ = folder;
  setWindowTitle(offer.form.title);
  resize(560, 380);
  choice_->hide();
  templates_ = {offer.form};
  {
    const QSignalBlocker quiet(list_);
    list_->clear();
    list_->addItem(offer.form.title);
    list_->setCurrentRow(0);
  }
  showTemplate(0);
  about_->setText("For " + offer.about + " in " + QDir::toNativeSeparators(folder) + ".\n\n" + offer.form.about);
  for (int i = 0; i < fields_.size(); i++) {
    const QString key = offer.form.fields[i].key;
    if (offer.values.contains(key))
      fields_[i]->setText(offer.values[key]);
    connect(fields_[i], &QLineEdit::textChanged, this, &TemplateDialog::look);
  }
  look();
}

void TemplateDialog::showEvent(QShowEvent *event) {
  QDialog::showEvent(event);
  makeRoom();
}

void TemplateDialog::makeRoom() {
  if (!isVisible())
    return;
  layout()->activate();
  const QWidget *page = scroll_->widget();
  const int width = scroll_->viewport()->width();
  const int needed = qMax(page->minimumSizeHint().height(), page->hasHeightForWidth() ? page->heightForWidth(width) : page->sizeHint().height());
  const int more = needed - scroll_->viewport()->height();
  if (more > 0)
    resize(this->width(), qMin(height() + more, screen()->availableGeometry().height() * 9 / 10));
}

void TemplateDialog::look() {
  QHash<QString, QString> values;
  for (int i = 0; i < fields_.size(); i++)
    values[offer_.form.fields[i].key] = fields_[i]->text();
  QString error;
  static const QRegularExpression made("(?:-O|--output=)([^\\s'\"]+)");
  QStringList there;
  for (auto m = made.globalMatch(offeredScript(offer_, offer_.form.fill(values, &error))); m.hasNext();) {
    const QString name = m.next().captured(1);
    for (const QString &file : {name, name + ".grd"})
      if (QFileInfo(folder_ + '/' + file).isFile() && !there.contains(file))
        there << file;
  }
  over_->setText(there.isEmpty() ? QString() : "In the folder already, and written new when the script runs: " + there.join(", ") + ".");
  over_->setStyleSheet("font-weight: bold");
  over_->setVisible(!there.isEmpty());
  makeRoom();
}

void TemplateDialog::reload(const QString &name) {
  list_->clear();
  templates_ = loadTemplates();
  int row = 0;
  for (int i = 0; i < templates_.size(); i++) {
    const Template &t = templates_[i];
    list_->addItem(t.title + (t.path.isEmpty() ? "" : t.built_in ? "  (changed)" : "  (own)"));
    if (t.name == name)
      row = i;
  }
  list_->setMinimumWidth(list_->sizeHintForColumn(0) + 24);
  list_->setCurrentRow(row);
}

void TemplateDialog::edit(const Template &start) {
  TemplateEditor editor(start, this);
  if (editor.exec() == QDialog::Accepted)
    reload(editor.savedName());
}

void TemplateDialog::removeOwn() {
  const Template t = templates_[list_->currentRow()];
  const QString question = t.built_in ? "Go back to the original of \"" + t.title + "\"? Your changed copy goes to the trash."
                                      : "Delete the template \"" + t.title + "\"? The file goes to the trash.";
  if (QMessageBox::question(this, "Template", question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
    return;
  if (QFile::moveToTrash(t.path))
    reload(t.name);
  else
    problem_->setText(t.path + ": cannot move this file to the trash.");
}

void TemplateDialog::showTemplate(int index) {
  delete form_;
  form_ = nullptr;
  fields_.clear();
  problem_->clear();
  if (index < 0 || index >= templates_.size())
    return;
  const Template &t = templates_[index];
  about_->setText(t.about);
  const QString mistake = t.problem();
  if (!mistake.isEmpty())
    problem_->setText("This template has a mistake: " + mistake + ".");
  create_->setEnabled(mistake.isEmpty());
  remove_->setEnabled(!t.path.isEmpty());
  remove_->setText(!t.path.isEmpty() && t.built_in ? "Use Original..." : "Delete...");
  form_ = new QWidget;
  auto *form = new QFormLayout(form_);
  form->setContentsMargins(0, 12, 0, 12);
  form->setRowWrapPolicy(QFormLayout::WrapAllRows);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow); // on macOS they stay short else
  for (const TemplateField &f : t.fields) {
    auto *line = new QLineEdit(f.value);
    line->setAccessibleName(f.key);
    form->addRow(f.question + ":", line);
    fields_ << line;
  }
  right_->insertWidget(1, form_);
  makeRoom();
}

void TemplateDialog::accept() {
  const int index = list_->currentRow();
  if (index < 0)
    return;
  QHash<QString, QString> values;
  for (int i = 0; i < fields_.size(); i++)
    values[templates_[index].fields[i].key] = fields_[i]->text();
  QString error;
  script_ = offeredScript(offer_, templates_[index].fill(values, &error));
  problem_->setText(error);
  if (error.isEmpty())
    QDialog::accept();
}

} // namespace hub
