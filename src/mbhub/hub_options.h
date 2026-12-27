/*--------------------------------------------------------------------
 *    The MB-system:  hub_options.h  26/12/2026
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
/* The panel for one node: its files, its options, and all options of its command to choose from. */
#ifndef HUB_OPTIONS_H_
#define HUB_OPTIONS_H_

#include <QWidget>

#include "hub_workflow.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTextBrowser;
class QTreeWidget;

namespace hub {

class OptionsPanel : public QWidget {
  Q_OBJECT
public:
  explicit OptionsPanel(QWidget *parent = nullptr);

  void showNode(const Workflow *workflow, int node, int selected = 0); // selected: how many, if several // -1: the settings of the script
  void setEditable(bool on);                         // off during a run
  OptionStyle style() const;
  void setStyle(OptionStyle style);
  void showError(const QString &text);
  void setSimple(bool on); // long names, and only the common options until "Show all"

signals:
  void settingEdited(int setting, const QString &value);
  void argumentsEdited(int node, const QVector<hub::Argument> &arguments);
  void styleChanged();

private:
  void fillUsed();
  void fillAvailable();
  void updateButtons();
  void showHelp(const Option *option);
  const Option *chosen() const; // in the list of all options
  void add();
  void remove();
  void changeValue(int argument, const QString &text);
  const Node *node() const;

  const Workflow *workflow_ = nullptr;
  int node_ = -1;
  bool editable_ = true, filling_ = false, simple_ = false;
  OptionStyle own_style_ = OptionStyle::Both; // as chosen by the person
  QWidget *style_row_, *adding_;
  QLabel *title_, *details_, *error_, *search_label_;
  QComboBox *style_;
  QTreeWidget *used_, *available_, *settings_;
  QPushButton *add_, *remove_;
  QLineEdit *search_, *value_;
  QCheckBox *all_;
  QTextBrowser *help_;
};

} // namespace hub

#endif
