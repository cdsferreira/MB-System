/*--------------------------------------------------------------------
 *    The MB-system:  hub_options.cc  26/12/2026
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

#include "hub_options.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace hub {

namespace {

constexpr int kRaw = Qt::UserRole;       // the value as written in the script, with quotes
constexpr int kIndex = Qt::UserRole + 1; // of the argument or option

/* edits values only, as they are written in the script */
class ValueDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &o, const QModelIndex &i) const override {
    return i.column() == 1 ? QStyledItemDelegate::createEditor(parent, o, i) : nullptr;
  }
  void setEditorData(QWidget *editor, const QModelIndex &i) const override {
    if (auto *line = qobject_cast<QLineEdit *>(editor))
      line->setText(i.data(kRaw).toString());
  }
};

QTreeWidget *newList(const QStringList &headers, const QString &name) {
  auto *t = new QTreeWidget;
  t->setHeaderLabels(headers);
  t->setRootIsDecorated(false);
  t->setAlternatingRowColors(true);
  t->setUniformRowHeights(true);
  t->setAccessibleName(name);
  t->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  return t;
}

QString firstSentence(const QString &help) {
  const QString line = help.section('\n', 0, 0);
  const int dot = line.indexOf(". ");
  return dot < 0 ? line : line.left(dot + 1);
}

} // namespace

OptionsPanel::OptionsPanel(QWidget *parent) : QWidget(parent) {
  title_ = new QLabel;
  title_->setWordWrap(true);
  title_->setTextFormat(Qt::PlainText);
  QFont f = title_->font();
  f.setBold(true);
  f.setPointSizeF(f.pointSizeF() * 1.2);
  title_->setFont(f);
  details_ = new QLabel;
  details_->setWordWrap(true);
  details_->setTextFormat(Qt::RichText);
  details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  style_ = new QComboBox;
  style_->addItems({"Long (--input)", "Short (-I)", "Both"});
  style_->setCurrentIndex(2);
  style_->setAccessibleName("Option names");
  style_->setToolTip("How options are shown, and how new ones are written into the script.\n"
                     "\"Both\" writes the long name. Options with only one name always show that one.");
  used_ = newList({"Option", "Value"}, "Options of this step");
  used_->setItemDelegate(new ValueDelegate(used_));
  used_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
  used_->setToolTip("Double-click a value to change it");
  settings_ = newList({"Setting", "Value", "Used by steps"}, "Settings of the script");
  settings_->setItemDelegate(new ValueDelegate(settings_));
  settings_->setToolTip("Double-click a value to change it");
  settings_->hide();
  remove_ = new QPushButton("Remove Option");
  error_ = new QLabel;
  error_->setWordWrap(true);
  error_->setTextFormat(Qt::PlainText);
  error_->setStyleSheet("color: #c62828");
  error_->hide();
  search_label_ = new QLabel("<b>Add an option</b>");
  search_ = new QLineEdit;
  search_->setPlaceholderText("Search all options: name, letter or explanation");
  search_->setClearButtonEnabled(true);
  all_ = new QCheckBox("Show all");
  available_ = newList({"Option", "Explanation"}, "Options to add");
  value_ = new QLineEdit;
  value_->setAccessibleName("Value of the new option");
  add_ = new QPushButton("Add Option");
  help_ = new QTextBrowser;
  help_->setAccessibleName("Explanation");

  style_row_ = new QWidget;
  auto *head = new QHBoxLayout(style_row_);
  head->setContentsMargins(0, 0, 0, 0);
  head->addWidget(new QLabel("Option names:"));
  head->addWidget(style_, 1);
  auto *upper = new QWidget;
  auto *u = new QVBoxLayout(upper);
  u->setContentsMargins(0, 0, 0, 0);
  u->addWidget(title_);
  u->addWidget(details_);
  u->addWidget(style_row_);
  u->addWidget(settings_, 1);
  u->addWidget(used_, 1);
  u->addWidget(remove_);
  u->addWidget(error_);
  u->addStretch(0); // under the text if there is no list
  auto *lower = adding_ = new QWidget;
  auto *l = new QVBoxLayout(lower);
  l->setContentsMargins(0, 0, 0, 0);
  auto *search = new QHBoxLayout;
  search->addWidget(search_, 1);
  search->addWidget(all_);
  auto *enter = new QHBoxLayout;
  enter->addWidget(value_, 1);
  enter->addWidget(add_);
  l->addWidget(search_label_);
  l->addLayout(search);
  l->addWidget(available_, 2);
  l->addLayout(enter);
  auto *split = new QSplitter(Qt::Vertical);
  split->addWidget(upper);
  split->addWidget(lower);
  split->addWidget(help_);
  split->setStretchFactor(0, 3);
  split->setStretchFactor(1, 3);
  split->setStretchFactor(2, 2);
  split->setChildrenCollapsible(false);
  auto *column = new QVBoxLayout(this);
  column->addWidget(split);

  connect(style_, &QComboBox::currentIndexChanged, this, [this] {
    fillUsed();
    fillAvailable();
    emit styleChanged();
  });
  connect(search_, &QLineEdit::textChanged, this, &OptionsPanel::fillAvailable);
  connect(all_, &QCheckBox::toggled, this, &OptionsPanel::fillAvailable);
  connect(used_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
    if (item && !filling_ && node())
      showHelp(node()->description ? node()->description->optionOf(node()->arguments[item->data(0, kIndex).toInt()]) : nullptr);
    updateButtons();
  });
  connect(settings_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
    if (filling_ || column != 1)
      return;
    const int index = item->data(0, kIndex).toInt();
    const QString text = item->text(1);
    QMetaObject::invokeMethod(this, [this, index, text] { emit settingEdited(index, text); }, Qt::QueuedConnection);
  });
  connect(used_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
    if (filling_ || column != 1)
      return;
    const int index = item->data(0, kIndex).toInt();
    const QString text = item->text(1);
    /* the list is filled again by the change: not inside its own signal */
    QMetaObject::invokeMethod(this, [this, index, text] { changeValue(index, text); }, Qt::QueuedConnection);
  });
  connect(available_, &QTreeWidget::currentItemChanged, this, [this] {
    if (filling_)
      return;
    value_->clear();
    showHelp(chosen());
    updateButtons();
  });
  connect(available_, &QTreeWidget::itemDoubleClicked, this, [this] {
    if (add_->isEnabled())
      add();
    else
      value_->setFocus();
  });
  connect(value_, &QLineEdit::textChanged, this, &OptionsPanel::updateButtons);
  connect(value_, &QLineEdit::returnPressed, this, [this] {
    if (add_->isEnabled())
      add();
  });
  connect(add_, &QPushButton::clicked, this, &OptionsPanel::add);
  connect(remove_, &QPushButton::clicked, this, &OptionsPanel::remove);
}

OptionStyle OptionsPanel::style() const { return OptionStyle(style_->currentIndex()); }
void OptionsPanel::setStyle(OptionStyle style) {
  own_style_ = style;
  if (!simple_)
    style_->setCurrentIndex(int(style));
}

void OptionsPanel::setSimple(bool on) {
  if (on == simple_)
    return;
  if (on)
    own_style_ = style();
  simple_ = on;
  style_row_->setVisible(!on);
  {
    const QSignalBlocker quiet(style_), too(all_); // not a choice of the person
    style_->setCurrentIndex(int(on ? OptionStyle::Long : own_style_));
    all_->setChecked(false);
  }
  showNode(workflow_, node_, 1);
}

const Node *OptionsPanel::node() const {
  return workflow_ && node_ >= 0 && node_ < workflow_->nodes().size() ? &workflow_->nodes()[node_] : nullptr;
}

void OptionsPanel::setEditable(bool on) {
  editable_ = on;
  updateButtons();
}

void OptionsPanel::showError(const QString &text) {
  error_->setText(text);
  error_->setVisible(!text.isEmpty());
}

void OptionsPanel::showNode(const Workflow *workflow, int index, int selected) {
  const bool other = index != node_ || workflow != workflow_;
  filling_ = true; // the lists belong to the node before; its option numbers do not fit the new one
  available_->clear();
  used_->clear();
  settings_->clear();
  filling_ = false;
  workflow_ = workflow;
  node_ = index;
  const Node *n = node();
  const QHash<int, QString> wrong = n ? workflow_->problems(node_) : QHash<int, QString>();
  QStringList reasons;
  for (int i = 0; n && i < n->arguments.size(); i++)
    if (wrong.contains(i))
      reasons << wrong[i];
  showError(reasons.join("\n"));
  if (other && index >= 0) {
    const QSignalBlocker quiet(search_), too(all_);
    search_->clear();
    if (simple_)
      all_->setChecked(false);
  }
  if (!n) {
    title_->setText(!workflow_ || workflow_->nodes().isEmpty() ? "No script" : selected > 1 ? QString("%1 steps selected").arg(selected) : QString("%1 steps").arg(workflow_->nodes().size()));
    filling_ = true;
    for (int i = 0; workflow_ && i < workflow_->settings().size(); i++) {
      const Setting &s = workflow_->settings()[i];
      QStringList users;
      for (int u : workflow_->usersOf(i))
        users << QString::number(u + 1);
      auto *item = new QTreeWidgetItem(settings_, {s.name, s.value, users.join(", ")});
      item->setData(0, kIndex, i);
      item->setData(1, kRaw, s.value);
      item->setFlags(item->flags() | Qt::ItemIsEditable);
      item->setToolTip(1, s.value);
      item->setToolTip(2, item->text(2));
    }
    filling_ = false;
    details_->setText(QString(settings_->topLevelItemCount() ? "Settings of the script. Double-click a value to change it.<br>" : "") +
                      (simple_ && workflow_ && !workflow_->zones().isEmpty() ? "The triangle of a zone shows its steps. " : "") + "Click a step to see its options and files.");
  }
  else {
    title_->setText(QString("%1. %2").arg(node_ + 1).arg(n->title));
    QString t = n->kind == NodeKind::Shell ? "Shell text, kept as it is in the script."
                                           : QString("<b>%1</b>").arg(n->command.toHtmlEscaped());
    if (n->kind == NodeKind::Plain)
      t += n->description ? ": its files are not described yet." : ": not an MB-System command that is described.";
    if (n->off)
      t += "<br><b>Switched off:</b> a comment in the script. It does not run, and no other step gets its files.";
    auto files = [&t](const QString &heading, const QVector<Pin> &pins, bool inputs) {
      if (pins.isEmpty())
        return;
      t += "<p>" + heading;
      for (const Pin &p : pins) {
        t += QString("<br>&nbsp;&nbsp;%1: <b>%2</b>").arg(p.name.toHtmlEscaped(), p.file.isEmpty() ? "not set" : p.file.toHtmlEscaped());
        if (p.is_default)
          t += " (default)";
        if (inputs && !p.linked && !p.file.isEmpty())
          t += " (from outside)";
      }
      t += "</p>";
    };
    files("Reads", n->inputs, true);
    files("Writes", n->outputs, false);
    details_->setText(t);
  }
  settings_->setVisible(!n && settings_->topLevelItemCount() > 0);
  const bool nothing = simple_ && !n; // no empty form
  used_->setVisible(!settings_->isVisibleTo(this) && !nothing);
  adding_->setVisible(!nothing);
  help_->setVisible(!nothing);
  remove_->setVisible(used_->isVisibleTo(this));
  fillUsed();
  fillAvailable();
  if (other)
    help_->clear();
}

void OptionsPanel::fillUsed() {
  filling_ = true;
  used_->clear();
  const Node *n = node();
  const QHash<int, QString> wrong = n ? workflow_->problems(node_) : QHash<int, QString>();
  if (n)
    for (int i = 0; i < n->arguments.size(); i++) {
      const Argument &a = n->arguments[i];
      const Option *o = n->description ? n->description->optionOf(a) : nullptr;
      auto *item = new QTreeWidgetItem(used_);
      item->setText(0, o ? o->display(style()) : a.unknown ? "unknown option" : "argument");
      const int cut = o ? o->sub.size() : 0; // GL of -MGL is part of the name
      const bool plain_cut = a.value.raw.startsWith(a.value.value.left(cut));
      item->setText(1, a.form == Argument::Flag ? "" : a.value.value.mid(cut));
      item->setData(1, kRaw, cut && plain_cut ? a.value.raw.mid(cut) : cut ? a.value.value.mid(cut) : a.value.raw);
      item->setData(0, kIndex, i);
      if (wrong.contains(i))
        for (int column : {0, 1}) {
          item->setForeground(column, QColor("#c62828"));
          item->setToolTip(column, wrong[i]);
        }
      if (a.form != Argument::Flag || (o && o->takes == Takes::OptionalValue))
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
  filling_ = false;
  updateButtons();
}

void OptionsPanel::fillAvailable() {
  filling_ = true;
  available_->clear();
  const Node *n = node();
  const Command *c = n ? n->description : nullptr;
  const bool described = c && !c->options.isEmpty();
  if (described) {
    const QString wanted = search_->text().trimmed();
    const bool every = all_->isChecked() || c->described.isEmpty();
    /* first the names that fit, then the explanations; common options before others */
    QVector<const Option *> found[4];
    for (const QVector<Option> *list : {&c->options, &c->sub_options})
      for (const Option &o : *list) {
        if (wanted.isEmpty() ? !(every || o.common) : !o.matches(wanted))
          continue;
        const bool in_name = !wanted.isEmpty() && (o.display().contains(wanted) || ("--" + o.long_name) == wanted);
        found[(wanted.isEmpty() || in_name ? 0 : 2) + (o.common ? 0 : 1)] << &o;
      }
    for (const auto &list : found)
      for (const Option *o : list) {
        auto *item = new QTreeWidgetItem(available_, {o->display(style()), o->help.isEmpty() ? "(no explanation in the man page)"
                                                                                             : firstSentence(o->help)});
        const bool sub = !o->sub.isEmpty();
        item->setData(0, kIndex, int(o - (sub ? c->sub_options.constData() : c->options.constData())) + (sub ? 100000 : 0));
      }
  }
  search_label_->setText(!described                                                    ? "<b>Add an argument</b>"
                         : search_->text().isEmpty() && !all_->isChecked() && !c->described.isEmpty()
                             ? QString("<b>Add an option</b> (common ones; search all %1)").arg(c->options.size() + c->sub_options.size())
                             : QString("<b>Add an option</b> (%1 of %2)")
                                   .arg(available_->topLevelItemCount())
                                   .arg(c->options.size() + c->sub_options.size()));
  search_->setEnabled(described);
  all_->setEnabled(described && !c->described.isEmpty());
  available_->setEnabled(described);
  value_->clear();
  filling_ = false;
  updateButtons();
}

const Option *OptionsPanel::chosen() const {
  const Node *n = node();
  const QTreeWidgetItem *item = available_->currentItem();
  if (!n || !n->description || !item)
    return nullptr;
  const int i = item->data(0, kIndex).toInt();
  return i >= 100000 ? &n->description->sub_options[i - 100000] : &n->description->options[i];
}

void OptionsPanel::updateButtons() {
  const Node *n = node();
  const bool can = editable_ && n && n->kind != NodeKind::Shell;
  remove_->setEnabled(can && used_->currentItem());
  used_->setEditTriggers(can ? QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed
                             : QAbstractItemView::NoEditTriggers);
  settings_->setEditTriggers(editable_ ? QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed
                                       : QAbstractItemView::NoEditTriggers);
  const Option *o = chosen();
  const bool free_text = can && (!n->description || n->description->options.isEmpty());
  QString hint, reason;
  bool ready = false, needs_value = false;
  if (free_text) {
    hint = "Argument, as in the script";
    needs_value = true;
    ready = !value_->text().isEmpty();
  }
  else if (can && o) {
    bool used = false;
    for (const Argument &a : n->arguments)
      used = used || a.key == o->key();
    if (used && o->takes != Takes::JoinedValues && !n->description->repeatable && n->kind == NodeKind::Described) {
      reason = "Already set. Double-click its value above to change it.";
      hint = reason;
    }
    else {
      needs_value = o->takes != Takes::Nothing;
      const bool must = o->takes == Takes::Value || (o->takes == Takes::JoinedValues && o->sub.isEmpty());
      hint = !needs_value ? "This option takes no value" : o->value.isEmpty() ? "Value" : "Value: " + o->value;
      if (needs_value && !must)
        hint += " (may be empty)";
      ready = !must || !value_->text().isEmpty();
    }
  }
  value_->setEnabled(needs_value);
  value_->setPlaceholderText(hint);
  add_->setEnabled(ready);
  add_->setText(free_text ? "Add Argument" : "Add Option");
  add_->setToolTip(reason);
}

void OptionsPanel::showHelp(const Option *o) {
  if (!o) {
    help_->clear();
    return;
  }
  QString t = "<b>" + o->display().toHtmlEscaped() + "</b>";
  if (!o->value.isEmpty())
    t += " &nbsp;<i>" + o->value.toHtmlEscaped() + "</i>";
  for (const QString &line : o->help.split('\n', Qt::SkipEmptyParts))
    t += line.startsWith(' ') ? "<br>&nbsp;&nbsp;" + line.trimmed().toHtmlEscaped() : "<p>" + line.toHtmlEscaped() + "</p>";
  if (!o->in_man)
    t += "<p><i>This option is not explained in the man page.</i></p>";
  help_->setHtml(t);
}

void OptionsPanel::add() {
  const Node *n = node();
  if (!n)
    return;
  QVector<Argument> arguments = n->arguments;
  if (const Option *o = chosen())
    addArgument(&arguments, newArgument(*o, completeValue(*o, value_->text()), style()));
  else {
    Argument a;
    a.value = readWord(quotedWord(value_->text()));
    addArgument(&arguments, a);
  }
  emit argumentsEdited(node_, arguments);
}

void OptionsPanel::remove() {
  const Node *n = node();
  const QTreeWidgetItem *item = used_->currentItem();
  if (!n || !item)
    return;
  QVector<Argument> arguments = n->arguments;
  removeArgument(&arguments, item->data(0, kIndex).toInt());
  emit argumentsEdited(node_, arguments);
}

void OptionsPanel::changeValue(int index, const QString &text) {
  const Node *n = node();
  if (!n || index >= n->arguments.size())
    return;
  QVector<Argument> arguments = n->arguments;
  Argument &a = arguments[index];
  const Option *o = n->description ? n->description->optionOf(a) : nullptr;
  if (text.isEmpty() && o && o->takes == Takes::OptionalValue) {
    a.form = Argument::Flag;
    a.value = {};
  }
  else if (text.isEmpty() && (!o || o->sub.isEmpty())) {
    fillUsed();
    showError("The value is missing. To take the option away, use Remove Option.");
    return;
  }
  else {
    if (a.form == Argument::Flag)
      a.form = Argument::Attached;
    a.value = readWord((o ? o->sub : QString()) + (text.isEmpty() ? QString() : quotedWord(o ? completeValue(*o, text) : text)));
  }
  emit argumentsEdited(node_, arguments);
}

} // namespace hub
