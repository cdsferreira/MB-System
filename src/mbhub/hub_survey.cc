/*--------------------------------------------------------------------
 *    The MB-system:  hub_survey.cc  26/12/2026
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

#include "hub_survey.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace hub {

/* the path of the folder, not the start of a longer name */
static QRegularExpression pathOf(const QString &folder) { return QRegularExpression(QRegularExpression::escape(folder) + "(?![\\w.-])"); }

SurveyPlan planSurvey(const Workflow &workflow, const QString &old_folder, const QString &new_folder) {
  SurveyPlan plan;
  const QDir from(old_folder), to(new_folder);
  plan.names_old_folder = workflow.text().contains(pathOf(QDir::cleanPath(old_folder)));
  auto warn = [&plan](const QString &text) {
    if (!plan.warnings.contains(text))
      plan.warnings << text;
  };
  for (const Node &n : workflow.nodes()) {
    if (n.off)
      continue;
    for (const Pin &p : n.inputs) {
      if (p.linked || p.listed || p.is_default || p.file.isEmpty() || p.file.startsWith('-') || p.file.startsWith('/') || p.file.startsWith('~') ||
          p.file.contains("files in ") || p.file.contains(QRegularExpression("[$`{\\n]")))
        continue;
      if (p.file.contains(QRegularExpression("[*?\\[]"))) {
        if (!to.entryList({p.file}, QDir::Files).isEmpty())
          continue;
        QStringList kinds;
        static const QRegularExpression swath("\\.(mb\\d+|all|kmall|s7k|gsf|jsf|xse|hsx|raw)$", QRegularExpression::CaseInsensitiveOption);
        for (const QString &f : to.entryList(QDir::Files)) {
          const QString kind = swath.match(f).captured(0);
          if (!kind.isEmpty() && !kinds.contains(kind))
            kinds << kind;
        }
        warn(QString("There is no file %1 in the new folder%2.").arg(p.file, kinds.isEmpty() ? QString() : "; it holds " + kinds.join(", ") + " files"));
        continue;
      }
      if (to.exists(p.file))
        continue;
      if (p.type == "datalist" || p.type == "swath") // names the files of the old survey
        warn(QString("%1 reads %2, which the new folder does not have.").arg(n.command, p.file));
      else if (from.exists(p.file) && !QFileInfo(from.filePath(p.file)).isDir() && !p.file.startsWith("../")) {
        if (!plan.files.contains(p.file))
          plan.files << p.file;
      }
      else
        warn(QString("%1 reads %2, which is not there.").arg(n.command, p.file));
    }
  }
  return plan;
}

bool createSurvey(const Workflow &workflow, const Catalog &catalog, const QString &old_folder, bool executable, const SurveyCopy &copy, QString *error) {
  const QDir from(old_folder), to(copy.folder);
  if (!QFileInfo(copy.folder).isDir()) {
    *error = "The folder does not exist: " + copy.folder;
    return false;
  }
  if (copy.name.isEmpty() || copy.name.contains('/')) {
    *error = "Give the script a name.";
    return false;
  }
  const QString path = to.filePath(copy.name);
  QStringList there;
  for (const QString &f : QStringList{copy.name, copy.name + ".mbhub"} + copy.files)
    if (to.exists(f))
      there << f;
  if (!there.isEmpty()) {
    *error = "Nothing was written, because the new folder already has " + there.join(", ") + ".";
    return false;
  }
  Workflow next = workflow;
  for (int i = 0; i < workflow.settings().size(); i++) {
    if (!copy.settings.contains(i) || copy.settings[i] == workflow.settings()[i].value)
      continue;
    const Edit e = next.withSetting(i, copy.settings[i]);
    if (!e.ok()) {
      *error = workflow.settings()[i].name + ": " + e.error;
      return false;
    }
    next = Workflow::fromText(e.text, catalog);
  }
  if (copy.replace_folder)
    next = Workflow::fromText(QString(next.text()).replace(pathOf(QDir::cleanPath(old_folder)), QDir::cleanPath(copy.folder).replace('\\', "\\\\")), catalog);
  if (next.nodes().size() != workflow.nodes().size()) {
    *error = "The name of the new folder would change the steps of the script. Untick the replacement of the folder.";
    return false;
  }
  for (int i = 0; i < next.nodes().size(); i++)
    next.setPosition(i, workflow.nodes()[i].position);
  for (const QString &f : copy.files) {
    to.mkpath(QFileInfo(f).path());
    if (!QFile::copy(from.filePath(f), to.filePath(f))) {
      *error = "Cannot copy " + from.filePath(f);
      return false;
    }
  }
  for (const auto &[name, data] : {std::pair(path, next.text().toUtf8()), std::pair(layoutPath(path), next.layoutJson())}) {
    QFile f(name);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly) || f.write(data) != data.size() || !f.flush()) {
      *error = name + ": " + f.errorString();
      return false;
    }
  }
  if (executable)
    QFile::setPermissions(path, QFile::permissions(path) | QFile::ExeOwner | QFile::ExeUser);
  return true;
}

/*--------------------------------------------------------------------*/

SurveyDialog::SurveyDialog(const Workflow &workflow, const Catalog &catalog, const QString &old_folder, const QString &script, QWidget *parent)
    : QDialog(parent), workflow_(workflow), catalog_(catalog), old_folder_(old_folder), old_script_(script) {
  setWindowTitle("Use for Another Survey");
  auto *text = new QLabel("Writes a copy of this script into the folder with the other data. This script and its folder stay as they are.");
  text->setWordWrap(true);
  folder_ = new QLineEdit;
  folder_->setPlaceholderText("Folder with the raw files of the other survey");
  auto *browse = new QPushButton("Choose...");
  auto *row = new QHBoxLayout;
  row->addWidget(folder_, 1);
  row->addWidget(browse);
  name_ = new QLineEdit(script.isEmpty() ? QString("workflow.sh") : QFileInfo(script).fileName());
  auto *form = new QFormLayout;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->addRow("New data folder:", row);
  form->addRow("Name of the script:", name_);
  settings_ = new QTreeWidget;
  settings_->setHeaderLabels({"Setting", "Value"});
  settings_->setRootIsDecorated(false);
  settings_->setAccessibleName("Settings");
  settings_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  for (const Setting &s : workflow.settings()) {
    auto *item = new QTreeWidgetItem(settings_, {s.name, s.value});
    item->setFlags(item->flags() | Qt::ItemIsEditable);
  }
  settings_->resizeColumnToContents(0);
  connect(settings_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) { settings_->editItem(item, 1); });
  auto *settings_label = new QLabel("Settings. Click a value to change it:");
  files_label_ = new QLabel("Files that the script also reads, to copy from the old folder:");
  files_ = new QListWidget;
  files_->setMaximumHeight(110);
  paths_ = new QCheckBox("Replace the old folder by the new one where the script names it");
  paths_->setChecked(true);
  warnings_ = new QLabel;
  warnings_->setWordWrap(true);
  warnings_->setTextFormat(Qt::PlainText);
  warnings_->setStyleSheet("color: #aa5500; font-weight: bold");
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
  create_ = buttons->addButton("Create and Open", QDialogButtonBox::AcceptRole);
  auto *layout = new QVBoxLayout(this);
  layout->addWidget(text);
  layout->addLayout(form);
  layout->addWidget(settings_label);
  layout->addWidget(settings_, 1);
  layout->addWidget(files_label_);
  layout->addWidget(files_);
  layout->addWidget(paths_);
  layout->addWidget(warnings_);
  if (workflow.settings().isEmpty())
    layout->addStretch(1); // else the labels take the space of the list
  layout->addWidget(buttons);
  settings_label->setVisible(!workflow.settings().isEmpty());
  settings_->setVisible(!workflow.settings().isEmpty());
  resize(640, 560);
  connect(browse, &QPushButton::clicked, this, [this] {
    const QString f = QFileDialog::getExistingDirectory(this, "Folder with the Other Data", folder_->text().isEmpty() ? QFileInfo(old_folder_).path() : folder_->text());
    if (!f.isEmpty())
      setFolder(f);
  });
  connect(folder_, &QLineEdit::textChanged, this, &SurveyDialog::look);
  connect(name_, &QLineEdit::textChanged, this, &SurveyDialog::look);
  connect(buttons, &QDialogButtonBox::accepted, this, &SurveyDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  look();
  if (workflow.settings().isEmpty())
    resize(width(), layout->totalHeightForWidth(width()));
}

void SurveyDialog::setFolder(const QString &folder) { folder_->setText(QDir::cleanPath(folder)); }

void SurveyDialog::look() {
  const QString folder = folder_->text().trimmed();
  const bool there = QFileInfo(folder).isDir(), same = there && QFileInfo(folder).canonicalFilePath() == QFileInfo(old_folder_).canonicalFilePath();
  files_->clear();
  SurveyPlan plan;
  if (there && !same) {
    plan = planSurvey(workflow_, old_folder_, folder);
    for (const QString &f : plan.files) {
      auto *item = new QListWidgetItem(f, files_);
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      item->setCheckState(Qt::Checked);
    }
    if (!name_->text().isEmpty() && QDir(folder).exists(name_->text()))
      plan.warnings.prepend("The new folder already has a file " + name_->text() + ". Give the script another name.");
  }
  else if (!folder.isEmpty())
    plan.warnings << (same ? "This is the folder of the present survey." : "This folder does not exist.");
  files_->setVisible(!plan.files.isEmpty());
  files_label_->setVisible(!plan.files.isEmpty());
  paths_->setVisible(plan.names_old_folder);
  warnings_->setText(plan.warnings.join('\n'));
  warnings_->setVisible(!plan.warnings.isEmpty());
  create_->setEnabled(there && !same && !name_->text().isEmpty() && !QDir(folder).exists(name_->text()));
}

void SurveyDialog::accept() {
  if (!create_->isEnabled())
    return;
  settings_->setCurrentItem(nullptr); // ends an open editor
  SurveyCopy copy;
  copy.folder = QDir::cleanPath(QFileInfo(folder_->text().trimmed()).absoluteFilePath());
  copy.name = name_->text();
  copy.replace_folder = paths_->isChecked();
  for (int i = 0; i < settings_->topLevelItemCount(); i++)
    copy.settings[i] = settings_->topLevelItem(i)->text(1);
  for (int i = 0; i < files_->count(); i++)
    if (files_->item(i)->checkState() == Qt::Checked)
      copy.files << files_->item(i)->text();
  QString error;
  if (!createSurvey(workflow_, catalog_, old_folder_, old_script_.isEmpty() || QFileInfo(old_script_).isExecutable(), copy, &error)) {
    warnings_->setText(error);
    warnings_->show();
    return;
  }
  created_ = copy.folder + '/' + copy.name;
  QDialog::accept();
}

} // namespace hub
