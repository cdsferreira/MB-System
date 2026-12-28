/*--------------------------------------------------------------------
 *    The MB-system:  hub_template_dialog.h  26/12/2026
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
/* The window to start a script from a template. */
#ifndef HUB_TEMPLATE_DIALOG_H_
#define HUB_TEMPLATE_DIALOG_H_

#include <QDialog>

#include "hub_folder.h"
#include "hub_template.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace hub {

/* changes the text of a template and saves it as an own one */
class TemplateEditor : public QDialog {
  Q_OBJECT
public:
  explicit TemplateEditor(const Template &start, QWidget *parent = nullptr);
  QString savedName() const { return saved_; }

public slots:
  void accept() override; // stays open, with a message, if it cannot be saved
  void reject() override; // asks about changes

private:
  void check();

  QString original_, saved_;
  QLineEdit *name_;
  QPlainTextEdit *text_;
  QLabel *problem_;
};

class TemplateDialog : public QDialog {
  Q_OBJECT
public:
  explicit TemplateDialog(QWidget *parent = nullptr);
  /* only this template, filled in for the files of a folder */
  TemplateDialog(const Offer &offer, const QString &folder, QWidget *parent = nullptr);
  QString script() const { return script_; }

public slots:
  void accept() override; // stays open, with a message, if a value cannot be used

protected:
  void showEvent(QShowEvent *event) override;

private:
  void makeRoom(); // for all of the form, as far as the screen has it
  void showTemplate(int index);
  void reload(const QString &name); // and select this one
  void edit(const Template &start);
  void removeOwn();
  void look(); // what the script would write over

  QVector<Template> templates_;
  Offer offer_;
  QString folder_; // empty: any template
  QWidget *choice_;
  QLabel *over_;
  QVector<QLineEdit *> fields_;
  QListWidget *list_;
  QLabel *about_, *problem_;
  QPushButton *edit_, *remove_, *create_;
  QWidget *form_ = nullptr;
  QScrollArea *scroll_;
  QVBoxLayout *right_; // in it: the boxes keep their height in a small window
  QString script_;
};

} // namespace hub

#endif
