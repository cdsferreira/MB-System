/*--------------------------------------------------------------------
 *    The MB-system:  hub_add.h  26/12/2026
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
/* The window to choose a new step: every command, by name or purpose, or free text. */
#ifndef HUB_ADD_H_
#define HUB_ADD_H_

#include <QDialog>

#include "hub_catalog.h"

class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QListWidget;

namespace hub {

class AddDialog : public QDialog {
  Q_OBJECT
public:
  /* with an output type only the commands that can read such files */
  AddDialog(const Catalog &catalog, const QString &output_type, QWidget *parent = nullptr);
  QString command() const; // a command of the list; empty: use text()
  QString text() const;    // what was typed

private:
  void fill();
  void update();

  const Catalog &catalog_;
  QString output_type_;
  QLineEdit *search_;
  QListWidget *list_;
  QLabel *help_;
  QDialogButtonBox *buttons_;
};

} // namespace hub

#endif
