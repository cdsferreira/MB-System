/*--------------------------------------------------------------------
 *    The MB-system:  hub_output.cc  26/12/2026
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

#include "hub_output.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QVBoxLayout>

namespace hub {

void pulseLines(QPlainTextEdit *text, qreal strength) {
  QList<QTextEdit::ExtraSelection> marks = text->extraSelections();
  QColor c = kRunningLine;
  c.setAlpha(45 + int(95 * strength));
  bool any = false;
  for (QTextEdit::ExtraSelection &e : marks)
    if ((e.format.background().color().rgba() & 0xffffff) == (kRunningLine.rgba() & 0xffffff)) { // whatever its alpha
      e.format.setBackground(c);
      any = true;
    }
  if (any)
    text->setExtraSelections(marks);
}

OutputPanel::OutputPanel(QWidget *parent) : QWidget(parent) {
  text_ = new QPlainTextEdit;
  text_->setReadOnly(true);
  text_->setUndoRedoEnabled(false);
  text_->setMaximumBlockCount(50000);
  text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  text_->setPlaceholderText("The output of the commands appears here.");
  text_->setAccessibleName("Output");
  input_ = new QLineEdit;
  input_->setPlaceholderText("Answer to a question of the running program");
  send_ = new QPushButton("Send");
  auto *row = new QHBoxLayout;
  row->addWidget(new QLabel("Input:"));
  row->addWidget(input_, 1);
  row->addWidget(send_);
  auto *column = new QVBoxLayout(this);
  column->setContentsMargins(0, 0, 0, 0);
  column->addWidget(text_, 1);
  column->addLayout(row);
  auto enter = [this] {
    emit inputEntered(input_->text() + "\n");
    input_->clear();
  };
  connect(input_, &QLineEdit::returnPressed, this, enter);
  connect(send_, &QPushButton::clicked, this, enter);
  setInputEnabled(false);
}

void OutputPanel::setInputEnabled(bool on) {
  input_->setEnabled(on);
  send_->setEnabled(on);
}

void OutputPanel::focusInput() { input_->setFocus(); }

QString OutputPanel::text() const { return text_->toPlainText(); }

void OutputPanel::clear() {
  clearMark();
  text_->clear();
  replace_line_ = binary_ = false;
}

void OutputPanel::insert(const QString &text, const QTextCharFormat &format) {
  QScrollBar *bar = text_->verticalScrollBar();
  const bool at_end = bar->value() >= bar->maximum() - 2; // else the user is reading further up
  QTextCursor c(text_->document());
  c.movePosition(QTextCursor::End);
  c.beginEditBlock();
  const QStringList parts = text.split('\r');
  for (int i = 0; i < parts.size(); i++) {
    if (i > 0)
      replace_line_ = true;
    if (parts[i].isEmpty())
      continue;
    if (replace_line_ && parts[i][0] != '\n') {
      c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
      c.removeSelectedText();
    }
    replace_line_ = false;
    c.insertText(parts[i], format);
  }
  c.endEditBlock();
  if (at_end)
    bar->setValue(bar->maximum());
  emit added(text);
}

void OutputPanel::append(const QString &text) {
  /* a data file sent to the terminal */
  qsizetype odd = 0;
  for (const QChar c : text)
    odd += c == QChar::ReplacementCharacter || (c < ' ' && c != '\n' && c != '\t' && c != '\r' && c != '\b' && c != '\f');
  if (odd > 20 && odd > text.size() / 20) {
    if (!binary_)
      insert("\n[data that is no text]\n", {});
    binary_ = true;
    return;
  }
  if (binary_ && text.size() < 200 && odd > 0) // the rest of it
    return;
  binary_ = false;
  /* a line without end would make each addition slower than the one before */
  constexpr int kLongest = 4000;
  QString t = text;
  int length = text_->document()->lastBlock().length() - 1;
  for (qsizetype i = 0; i < t.size(); i++) {
    if (t[i] == '\n' || t[i] == '\r')
      length = 0;
    else if (++length > kLongest) {
      t.insert(i, '\n');
      length = 0;
    }
  }
  insert(t, {});
}

void OutputPanel::appendCommand(const QString &text) {
  const int first = qMax(0, text_->document()->characterCount() - 1);
  insert(text + "\n", {});
  QList<QTextEdit::ExtraSelection> marks;
  for (QTextBlock b = text_->document()->findBlock(first); b.isValid() && b.next().isValid(); b = b.next()) {
    QTextEdit::ExtraSelection e;
    e.format.setProperty(QTextFormat::FullWidthSelection, true);
    e.format.setBackground(kRunningLine);
    e.cursor = QTextCursor(b);
    marks << e;
  }
  text_->setExtraSelections(marks);
}

void OutputPanel::clearMark() { text_->setExtraSelections({}); }

void OutputPanel::appendNote(const QString &text, const QColor &color) {
  QTextCharFormat f;
  f.setFontWeight(QFont::Bold);
  if (color.isValid())
    f.setForeground(color);
  const bool new_line = !text_->document()->lastBlock().text().isEmpty();
  replace_line_ = binary_ = false;
  insert((new_line ? "\n" : "") + text + "\n", f);
}

} // namespace hub
